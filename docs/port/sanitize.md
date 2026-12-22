# Checking builds: finding native-port bugs over the whole route

The game's C matches the ROM under CodeWarrior. Some of it only works because of that compiler: a value left in a
register, a local that happens to follow another, a byte the stack happened to hold. These builds and tools look for
that class over the scripted route (`tools/input/`, all of it, ~10 minutes a build) and, where it can be done, over all
of the code whether the route reaches it or not.

## Commands

    python3 tools/sansweep.py libs        # once: libasan.i686 and libubsan.i686 unpacked under build/sanlibs (no root)
    tools/container.sh run cmake -S . -B build/san -G Ninja -DKHR_SANITIZE=address,undefined \
        -DKHR_SAN_LIBDIR=$PWD/build/sanlibs/usr/lib
    tools/container.sh run ninja -C build/san
    python3 tools/sansweep.py run linux --out build/sweep/base            # the ordinary build: frames and saves
    python3 tools/sansweep.py run san --out build/sweep/san --saves-from build/sweep/base
    python3 tools/sansweep.py report build/sweep/san                      # one entry a site; exit 1 if any is new
    python3 tools/sansweep.py compare build/sweep/base build/sweep/san    # must be the same

The owner can instead install the packages in the container (`dnf install libasan.i686 libubsan.i686`) and leave
`KHR_SAN_LIBDIR` out. `--saves-from` starts every script from another run's save, so one script's difference does not
spread to the next and all of them run at once. A run's logs, frames and saves are game data (under `build/`).

| Build (CMake option) | Finds | Tool |
|---|---|---|
| `KHR_SANITIZE=address,undefined` | reads and writes outside a local, into freed or unallocated heap; shifts past the width, indexes past an array, misaligned and NULL accesses, float conversions out of range | `sansweep.py report` |
| `KHR_AUTO_INIT=pattern` and `=zero` | reads of uninitialised locals: the two builds must play the same | `sansweep.py compare`, then `bisect_init.py` |
| `KHR_CALLTRACE=ON` | results taken from `void` functions, arguments never passed; indirect calls as the route made them, direct ones (`--static`) in all of the code | `sansweep.py calls` |
| the `KHR_CALLTRACE` build | 64-bit arguments one side declares as words (the ARM EABI places them elsewhere); `--narrow`: parameters declared wider by the caller | `sansweep.py prototypes calls` |
| the `KHR_CALLTRACE` builds of x86 and armhf | calls GCC makes in another order on the two (`order`); where two runs part (`part`, with `KHR_CALLLOG`; `docs/port/arm.md`) | `sansweep.py order`, `part` |
| any plain build | GCC's flow warnings, which the build hides, for every game unit | `sansweep.py warnings linux` |

`tools/romdis.py <function>` prints the ROM's code of a function with the C names of what it calls (needs capstone and a
decomp checkout with the ROM extracted). No finding is fixed or suppressed without it.

## How the sanitizers are fitted to the game

- **Threads** run on ucontext stacks: `host/linux/context_ucontext.c` tells the sanitizer of each switch, and clears the
  marks of an abandoned stack when its addresses are used again. Stacks are four times the size (red zones).
- **The game's globals** lie in module images at DS offsets: no red zones between them (`asan-globals=0`), and UBSan's
  object-size reports on them mean nothing (a symbol's neighbour is where the DS has it). The port's own globals have
  red zones, so a table index far outside an image is still seen.
- **The game's heaps** (NNS expanded heaps) are poisoned by `runtime/khr_sanheap.c`: free blocks, block headers and freed
  memory. Its three entry points replace the game's at link time; the heaps' layout does not change. Blocks are 4-aligned
  and the shadow counts in 8, so up to 4 bytes just before some blocks go unseen. Frame heaps (the sound archive's) and
  the fixed DS regions are not covered.
- **The HAL's copies** are instrumented, so a copy that runs over is reported with the game's function above it.
- `-fwrapv` makes signed overflow defined in every build and division by zero has the DS's result: neither is checked.
- `inline` functions are always inlined in these builds: C99 `inline` has no definition of its own to call.
- One-element arrays that stand for tables are reported when a field follows them (`bounds`): look at the ROM's address
  arithmetic, then suppress.

Reports go to stderr and the run goes on. `tools/sansweep.supp` lists the sites that need no change, each with its reason;
an entry is one site or one call path, never a whole kind, except the object-size reports on static data.

## `sansweep.py calls`

The game is compiled with GCC's function hooks (`runtime/khr_calltrace.c` records every function and return address once)
and with a dump of each unit's calls. For each call the tool sets the C at the call against the C of the function it
reaches, following `return f();` through forwarders, and with `--rom` leaves out arguments the ROM's callee never reads.
`KHR_CALLTRACE_EAX=<value>` leaves that value in the result register of `void` functions: runs with two values must play
the same.

The decomp's `tools/abi_scan.py` does the direct calls from the ROM's side; this does indirect calls (tables, handlers)
and what the link really bound.

## Findings (branch `sanitize`)

What could misbehave on the Vita first. "Vita" says what the ARM build does with the same C: a `void` function often still
leaves the right value in r0 there, by luck of the last call.

| Finding | Where | DS | Native before | Vita |
|---|---|---|---|---|
| The random seed after every results screen, from the wrong registers | `CloseResultsSession_020bae34` | r1, r2 | right on x86 | wrong: (u32, u64) puts the u64 in r2, r3. Every fight's random numbers after it |
| A message tag's frame time from the wrong stack word | `func_ov027_020b7828` | sp + 4 | right on x86 | wrong: the callee looks at sp + 8 (the "next" cursor's animation) |
| Uninitialised byte decides how an actor meets a moving target | `MoveActorAndSnapToGround_02037870` (first query, +0x3e) | the stack's byte, not set by the ROM either | the stack's byte: with other garbage `traverse3`, `traverse8` and `traverse9` play differently | same risk; now 0, the value the second query sets |
| Enemies find no nearest companion, and draw other random numbers after it (branch `arm-route`) | `FindNearestCommandEntry_02096a04` (`best` unset) | the caller's r5, an address or 0x18ed2: larger than any distance | right on x86 | wrong: an address above 0x80000000 is less than any distance |
| The order of contacts at a moving target, from the stack (branch `arm-route`) | `ResolveCollisionTreeContacts_01ffb4f8` (`time` after a static test) | the stack's word, positive or -1 | the stack's word (8 where seen) | an address there is negative: another contact first |
| Enemy gauges update with a garbage owner | `func_ov059_020cbe80` | owner in r1 | one argument passed | r1 is whatever the address computation left |
| Model archives shrunk with a missing size | `NNS_SndPlayerPause_0202a280` (really the heap's resize) | size in r2 | works only as a tail jump | same |
| Party size, movie counter | `func_ov025_020b6310`, `func_ov040_020bda6c` | r0 | garbage | r0 by luck |
| Script commands decide on a `void` handler's result: the event script can hang | `ScriptCmd_BindActorTarget_0208ddc8`, `ScriptCmd_ResetAndDispatch_020bdcc8`, `_020be53c` | r0 | eax by luck; the call-recording build hung in 12 of the 17 scripts | r0 by luck |
| A pointer stored through a `void` factory's "result" | `DispatchCommandHandler_020ad508` | the new cue | wrote 4 bytes through garbage (into code in the ASan build: a crash) | r0 by luck |
| Music ends when the read count is garbage | `func_0202178c` | byte count | eax by luck | r0 by luck |
| File opened by name fails | `func_0200cc40`, `func_0200cd70` | FS result | eax by luck; failed in the ASan build | r0 by luck |
| Capsule collisions hit or miss at random | `TestCapsuleAgainstCylinder_02040548`, `TestCylinderAgainstSegment_0203b5d4`, `func_02041064` | r0 | eax | r0 by luck |
| Scene handles from `void` init handlers | 12 functions, overlays 22 and 28-38 | r0 | eax | r0 by luck |
| Record menu graphics: a register read at its DS address | `GetBGExtPlttSlot_0202aee4`, `G2D_GetExtendedPaletteSlot_02015ea4` | BGnCNT | a crash (0x04000009) | the same crash |
| 8/16-bit results with garbage above them | 159 functions; `FixedPointAtan2_020062bc` read a table out of range | widened by the callee | garbage upper half | right (the ARM ABI widens) |
| Argument lists taken as `&last + 4` | 25 variadic functions (`OS_SPrintf`, ...) | the stack | works while the compiler keeps the parameter at home | the same |
| Item menu gauges | `_fp_init_02029570` | returns its argument | garbage | r0 by luck |

Fixed by named patches (`port/patches/`: `void-result`, `dropped-argument`, `wide-argument`, `uninitialised`) and three rules of the redirect
pass (`tools/gen/redirect.py`). All are listed for the fork in `docs/tech_debt.md`.

Looked into and left alone (`tools/sansweep.supp` has the site list):
- the ROM reads the same bytes and nothing uses them: a 3x3 matrix sent or multiplied as 4x3 (the row is replaced), two of
  four attribute bytes set for the player, a 3-halfword record copied as 4;
- the ROM has the bug too: `BeginStageEntries` caches slot 0, whose index is 0xffff, so 0 and 0x99a are written 0x218a74 bytes
  past the stage manager (the arena has the DS's layout, so the same place);
- misaligned reads that give the same value on the DS, x86 and ARMv7 (message sizes; index-only animation frames);
- OAM uploads from a buffer freed since they were queued;
- two uninitialised locals whose value the ROM takes from the stack too, never reached with an effect on the route:
  `UpdateActorHoverHeight_0208fc68` (the bob of a hovering actor that does not bob) and `ScriptCmd_PlaceActor_0208e0ec` (the
  heading when no ground is found under the place);
- arguments narrower than the caller declares them: the ROM's callee and the Vita's trust the register, x86 cuts the value.
  Only a value out of range would tell them apart; none is known;
- one address reached through two symbols in one unit (33 units: GCC may assume they do not overlap): none stores through one
  and reads through the other.

The two 64-bit arguments were found by following the armhf build's old difference in Tidus's battle (`docs/port/arm.md`) back
to its first cause: the script's guard roll, then the random numbers, then their seed.

The sweep was run again after the merge with main, over all 29 scripts (`traverse12` to `traverse17`, `avatar1` to `avatar6`
added): the four checking builds give the ordinary build's 515 frames. Five new sites: two are one bug, `UpdatePanelEditInput_0206d2e8`'s
two-byte local that a handler stores four bytes into (patched), three need no change (in the suppression list, or the same read
reported at two lines).

## Not covered

Code the route does not reach is checked by the compiler's warnings and the static call check only. Frame heaps, VRAM and the
DTCM/ITCM ranges have no bounds. Reads of uninitialised heap are not looked for (the engine's heaps clear each block). Wireless
play and the settings menu's window code are not run headless.
