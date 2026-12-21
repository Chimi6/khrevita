# Scripted input and the fast clock

Headless runs are driven by a script of button presses by frame number, and run on a
virtual clock so a scripted run is fast and gives the same frames every time.

## The fast clock (`KHR_FAST`)

`KHR_FAST=1` (the default when `KHR_HEADLESS=1`; `KHR_FAST=0` turns it off; windowed
play keeps real time) replaces the host clock by a count of ARM9 bus cycles
(33.513982 MHz) that moves only when the game waits (`port/runtime/khr_irq.c`):
- a halt or BIOS wait (`OS_Halt`, `IntrWait`, `VBlankIntrWait`) jumps to the next
  event: the next VBlank, the armed OS alarm (timer 1) or the next sound alarm;
- a spin on the VBlank counter (`func_01ff80d4` read 256 times with nothing changed, the
  movie loop) does the same (a frame that only looks at the counter a few times, as the Stat
  Matrix does, is not a spin);
- each `OS_GetTick` read moves it one tick (64 cycles), so loops timed by the tick end.

VBlank, OS alarms, sound alarms and `OS_GetTick` all read this clock. Nothing depends on
the host's speed, so frame N is the same picture in every run of the same build. A run
from boot to the first field (frame ~15,000) takes about 4 s (some 3,800 frames a
second with the container's start-up; headless frames are not rendered unless dumped).

## `KHR_INPUT`

Either inline, steps joined by `;`:

    KHR_INPUT="1700-1705:A;2600-7300/60:START"

or a file, `KHR_INPUT=@path`, one step per line, `#` starting a comment:

    FIRST[-LAST][/PERIOD[*HOLD]]  KEYS     # comment

- `FIRST-LAST`: VBlank frame numbers (inclusive); `FIRST` alone is one frame.
- `/PERIOD`: press the keys for `HOLD` frames (default 4) at the start of every
  `PERIOD` frames from `FIRST` to `LAST` (repeated presses, e.g. to skip movies or
  advance dialogue).
- `KEYS`: joined by `+`: `A B X Y L R START SELECT UP DOWN LEFT RIGHT` (any case).
  `:` or blanks separate the range from the keys.

At most 512 steps. Keys from the script are added to the host's (keyboard/controller)
in a window.

## Checked-in scripts (`tools/input/`)

Only frame ranges and keys: no game data.

| Script | What it does |
|---|---|
| `newgame_to_field.txt` | blank save, NEW GAME, the opening and Disney Castle movies skipped with START, the opening scene's dialogue advanced with A; the first field runs from about frame 8,500 |
| `first_battle.txt` | a new game through the Station of Awakening's events: the centre, the sword taken (Yes), the shield given up (Yes), the form confirmed (Yes), Disney Castle, the rainbow stair and the Shadows' cutscene, to the battle field at ~21,080; then the first battle: tutorials, 400 frames standing still (two hits taken), attacks through the Shadow waves, a level up and the main menu tutorial (~26,600; the Level Up chip install from the main menu is not scripted) |
| `awakening.txt` | `first_battle.txt`, then the main menu (START), the Stat Matrix and its tutorials, the Level Up chip installed (LV 2), back to the field, the save point, a save in slot 1 (~30,260: the save file is written), the door opened with the Keyblade, the Destiny Islands title card (~31,800), Sora's lines and the Destiny Islands field (~34,800) |
| `continue_awakening.txt` | with a copy of the save `awakening.txt` writes as `KHR_SAVE`: CONTINUE, slot 1, Yes, the save point (~2,350), the door, Destiny Islands (~3,600) and its field (~6,500): the same place |
| `field_walk.txt` | the same to the field, then Sora walks DOWN, LEFT, RIGHT and UP round the Station of Awakening's platform (frames 9,000-9,600), avoiding the centre, whose event starts the story (`first_battle.txt`) |

Regression check (the field's HUD on the bottom screen at frame 14,900):

    tools/container.sh run env KHR_HEADLESS=1 KHR_SAVE=build/run/t.sav \
        KHR_INPUT=@tools/input/newgame_to_field.txt KHR_DUMP_DIR=build/run \
        KHR_DUMP_FRAME=14900 build/linux/khrevita <rom>

Use a fresh `KHR_SAVE` (or the same file each time: the game reads it but this script
never saves). `awakening.txt` writes its save file and expects a blank one (with a save the
title preselects CONTINUE); give `continue_awakening.txt` a copy of that file:

    tools/container.sh run env KHR_HEADLESS=1 KHR_SAVE=build/run/a.sav \
        KHR_INPUT=@tools/input/awakening.txt KHR_DUMP_DIR=build/run KHR_DUMP_FRAME=34800 build/linux/khrevita <rom>
    cp build/run/a.sav build/run/c.sav
    tools/container.sh run env KHR_HEADLESS=1 KHR_SAVE=build/run/c.sav \
        KHR_INPUT=@tools/input/continue_awakening.txt KHR_DUMP_DIR=build/run KHR_DUMP_FRAME=6600 build/linux/khrevita <rom>

Two runs of a script give the same frames and the same save file. They did not before the
random seed's patch (boot log stop 86): if they ever differ again, compare a run under
`setarch -R` (no ASLR) to find a value that depends on host addresses. Frame numbers shift when a fix changes how the game waits (a load that
used to stall, for example); re-check the script after such changes.

## Traces through the container (debugging)

`tools/container.sh run` (distrobox) drops output when a trace prints quickly: write stderr to a
file inside the container instead, `tools/container.sh run bash -c "env ... build/linux/khrevita
<rom> 2> build/run/log.txt"`. `KHR_TRACE_OVERLAYS=1` prints overlay loads and unloads and the
overlay each dispatch thunk picks (`docs/port/link.md`).

## `KHR_WATCH` (debugging)

`KHR_WATCH=0xADDR[,0xADDR...]` (up to 4 host addresses, 4 bytes each) sets hardware
write watchpoints (`perf_event_open`, `port/host/linux/watch.c`): every write prints the
new value and the writer's backtrace. On the fast clock with the static arenas a heap
address is the same in every run of a build, so an address printed by one run can be
watched in the next.

## `KHR_TRACE_SCRIPT` (debugging)

`KHR_TRACE_SCRIPT=1` prints every command the script VM runs (event, field-session and battle
scripts) on stderr, as `SCR <frame> <vm> <group>:<index> <handler> <operand words>`; a command
whose group has no handler table shows `(no table)` (the VM skips it). Event scripts are the
entries of `ev/EV_<world>.p2` (`KHR_TRACE_FILES` shows which entry is opened). Wait commands
repeat every frame, so filter them (`grep -v thumbStep`).

## 3D and display dumps (debugging)

- `KHR_TRACE_GX=N`: every geometry command of list N (the N-th SwapBuffers) on stderr, as
  `gx <command> <parameters>`; `KHR_TRACE_GX_BT=cc` adds a backtrace after each command `cc` (hex).
  The list number of a frame is the first line of its `KHR_DUMP_POLYS` file.
- `KHR_DUMP_POLYS=1`: beside each dumped frame, `polys_<N>.txt`, the 3D list shown (attributes,
  texture and palette words, screen vertices with z, w, colour and texel coordinates).
- `KHR_DUMP_STATE=1`: beside each dumped frame, `state_<N>.bin`: the I/O registers (0x4000 bytes),
  palettes (0x800), OAM (0x800) and `khr_hw_vram`, in that order (game data: keep under `build/`).
