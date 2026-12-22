# The oracle: the port against an emulated DS

"Is this picture right?" used to be judged by eye or by the port's own software renderer, which can share a mistake.
`tools/oracle.py` asks a DS instead: the ROM's own code and the DS's own 2D, 3D and sound hardware, as emulated by
melonDS's core. Everything it makes is game data and stays under `build/oracle/` and `docs/generated/oracle/`.

## The emulator (outside this repository)

`../references/ds-oracle/` is a small headless frontend of our own, a program apart: it links an unmodified melonDS
checkout (`../references/melonDS`), so it is GPL-3.0-or-later and nothing of it is copied into, linked into or committed to
this repository (MIT). melonDS's authors do not accept AI-made changes: the checkout stays as upstream has it, and nothing
goes back to them. It boots the cartridge directly with melonDS's built-in free BIOS replacement and made-up firmware: no
Nintendo BIOS or firmware is needed. Build it as its README says (64-bit, on the host); `KHR_DS_ORACLE` names another binary.
Its line protocol (run frames or game turns with keys, read and write memory, screenshots, save memory, sound) is in the
comment at the top of its `main.cpp`; `tools/dsoracle.py` (`DS`) speaks it. Needs numpy and Pillow.

## Commands

    python3 tools/oracle.py port [SCRIPT ...]      # the port's runs: dumps, state traces, saves (build/oracle/port, 2 GB for all)
    python3 tools/oracle.py replay [SCRIPT ...]    # drawing: a line per `# shot` frame (all 452: some minutes)
    python3 tools/oracle.py redraw [SCRIPT ...]    # drawing again from the same dumps, without the game (--soft: the reference)
    python3 tools/oracle.py follow [SCRIPT ...]    # play (-v: where the script's clock moved)
    python3 tools/oracle.py sound                  # a few passages (about a minute)
    python3 tools/oracle.py gallery                # the main checkout's docs/generated/oracle/index.html: DS | port | difference

Routine use: `port` once after a change, then `replay` for a drawing change, `follow traverse8 traverse` for a change in
game code or the runtime. A busy computer makes `follow` slow: it needs a core for each job.

**replay** compares drawing alone. With `KHR_DUMP_STATE=1 KHR_DUMP_GX=8` the port writes, beside a dumped frame, its registers,
palettes, OAM and VRAM and the geometry commands of the last eight 3D lists (`port/runtime/khr_gxdump.c`). The emulated DS,
its game parked, gets the same memory and a 13-instruction program that feeds the commands to GXFIFO, and draws the frame.
Same input, so a pixel that differs is the drawing. `off` counts pixels more than 1/63 apart, `far` more than 8/63, `block` is
the largest difference of an 8x8 block's mean (0-255): texture sampling evens out there, a missing object does not (look at
anything over 45). What changes during a frame (a fade's step) can differ: three shots' lower screens do.

**redraw** is for work on the renderers: `build/linux/draw_replay` (`port/tests/draw_replay.c`) puts each dump through this build's
geometry engine and either renderer, and the pictures are compared with the DS's of the last `replay`: all shots in half a minute, those whose
numbers changed listed. With the build that made the dumps nothing changes. `KHR_3D*` switches are passed on; `--tag` names the pictures'
folder (145 MB a run). Run it in the container, as `oracle.py` does: another GL driver gives other pictures.

**follow** compares play. The ROM starts from the save the port's run started from and gets the same input script. The two
are kept together by the game's own state, never by time (`tools/dsfollow.py`): `KHR_TRACE_SYNC=<file>`
(`port/runtime/khr_synctrace.c`) writes the scene, session state, room, event script position, Sora, camera and random state
for each frame of the port; the same variables are read from the DS's RAM (the decomp's names carry their addresses, and the
main arena's allocations fall on the same offsets).
- The script goes on by turns of the main loop, not frames: a DS that drops frames gets the keys at the same turn.
- Where the DS loads for longer the script waits; where it arrives, it goes to the frame the port arrived at.
- A turn of the port reads the keys set at the VBlank before it.
- Sora's and the camera's positions tell the exact turn while they move.
- The DS gets the port's random state where it arrives somewhere, so system sectors have the same rooms and fights can go alike.
- `KHR_CHEAT` is patched into the DS's code (not for turn battles) and `KHR_TELEPORT` is followed.
- `--puppet` puts Sora where the port's stands: for looking at a place, not a play-through.

How reliable: outside fights the two are the same to the last bit (below), so a difference there is real. In fights small
differences in timing (a dropped frame, a longer load) change what enemies do; once a fight parts, compare what is on
screen, not where. The follower then goes on at the next room, if the fight still ends.

## Results (2026-12-22)

**Play.** The port's game is the DS's, bit for bit, wherever the same inputs reach the same turn: Sora's position (1/4096
units) is identical for 8,896 of the 9,179 DS frames of `traverse.txt` in which both have one, for 13,434 of 18,209 of `awakening.txt` (it parts in
the fights and comes back after them), and the whole of `traverse8.txt`'s first system sector floor (8,279 turns with its fights, the same HP and random state).
12 of the 29 scripts play to their end on the ROM: `newgame_to_field`, `field_walk`, `first_battle`, `awakening`,
`continue_awakening`, `traverse`, `traverse4`, `traverse11`, `traverse12`, `traverse13`, `traverse15`, `avatar6`; `traverse2`,
`traverse16` (63,190 of 71,500) and `avatar1` get to their last stretch. The others stop where a fight that went another way
leaves the script without what it needs. Why a fight parts is undecided (a dropped frame, a longer load and the random state
are enough to do it); no port bug was found behind one. `avatar1` shows letters the port hands out by itself (`tag_letters`), so
from 15,050 on it is not comparable.

**Drawing** (452 frames). The 2D engines are exact: no pixel of a 2D-only screen differs by more than a rounding step. In 3D:

*(The table is as found. 1, 2 and 4 are fixed since, on branch `render-fixes`; next paragraph.)*

| | What | Verdict, evidence |
|---|---|---|
| 1 | GL only (`render/khr_gl3d.c`, `draw_batch`): opaque texels of a polygon with a translucent texture (A3I5, A5I3) are drawn as translucent. They mark the stencil with the polygon ID, so a later polygon of that ID is not drawn over them, and they leave no depth. Seen as: the Stat Matrix's grey slots through the chip list (`islands` 13400), Sora's shadow too small in system sectors (`traverse3` 27200), floor patterns missing (`traverse8` 14830), a ring cut (`traverse5` 11750) | **Our bug.** The software renderer agrees with the DS. On the DS a pixel of alpha 31 is an opaque one: it writes depth and clears the translucent ID. Drawing such batches in two passes (alpha 31 as opaque; the rest) took `islands` 13400 from 1,512 far pixels to 0 and `traverse3` 27200's block from 89 to 42 |
| 2 | Both renderers: at equal depth a front-facing polygon's pixel is drawn over an opaque back-facing one on the DS; ours asks for less. Seen as: the glow over the Stat Matrix's lit chip missing (`awakening` 27600: 308 pixels; the glow quad and the chip are both at z 0.000, wound opposite ways) | **Our bug**, small: `plot` in `gpu/gpu3d.c` and the depth function in GL. On the DS, leaving the glow out changes these same pixels |
| 3 | Both: vertices keep fractions of a pixel. The DS cuts a vertex's screen x and y to whole pixels and samples at the pixel's corner. `x = floor(x) + 0.5`, the same for y, in `finish_polygon` makes the title's logo exact (1,006 far pixels to 0) and takes 27-40 % of the far pixels from the software renderer's field frames (five of `traverse`), next to none from GL's | **Ours**, a choice: right at the DS's resolution, but whole pixels make the picture tremble as on a DS, unwanted at 960x544 and between two lists |
| 4 | GL only: parts of Sora's belt chain, shoe edges and thin lines go under the polygon beside them (`traverse7` 8000, `traverse6` 3260, `traverse9` 48000) | **Ours, cause not proven.** Not the depth buffer's precision (15-bit depths change nothing). Likely the depth inside polygons whose attributes are not one plane, which GL takes from two triangles and the DS from edge and row |
| 5 | A fade one step apart on three lower screens (`traverse7` 2350, `traverse17` 2335, `islands` 92800) | Timing only: the register changes during the frame |

**Fixed since** (2026-12-22; `render.md` "Like the DS", each with a switch). Over all 697 shots of the 48 scripts GL's far pixels went from
1,562,350 to 1,504,494 and those far from the software reference from 111,617 to 38,038. 446 shots changed: 427 are nearer to the DS, 4 as
near, 15 farther by 1 to 14 pixels (a sample beside another where something now shows that did not).
- 1 (far 1,512 to 0 in `islands` 13400) and 2 (`awakening` 27600: 148 to 0).
- 4 was three things. The belt chain: GL's depth inside a quad whose corners are not on one plane (proven: with a section a row the
  chain is whole, `traverse7` 8000 block 69 to 24). `traverse6` 3260: Sora's shadow fell on himself (far 2,456 to 1,401; 236 shots were
  touched by it). The thin lines of `traverse9` 48000: stripes less than a pixel high, or with the upper edge on a row of pixel centres.
- 3 stays (`render.md`: why). What is left in 3D fields is mostly texture sampling a fraction of a pixel aside.

**Doubts settled.**
- The white dome with a black silhouette (`traverse7` 6150): right. The silhouette is the bug Large Body, black by its texture,
  near the camera; the dome is its charge's shock disc. The DS draws the port's frame the same, and the ROM shows the disc in front
  of a black Large Body in that fight.
- No key marker on the START-GOAL bar (`traverse16` 35000, 48000, 51000): right. The marker blinks: the ROM's bar is without it at
  18000, 35000, 48000 and 51000 and has it at 46000.
- The upside-down view (`traverse16` 48000): right. The ROM turns the stage over too (46000: Sora hangs from the ceiling on both).
- The green pattern over the red sky in the Storm-tossed Island's opening (arrival + 200 to 500 frames, now ~45,700): drawn right (the
  DS draws the same from the port's frames at 45720-46040: the Darkside's body in a green block texture as it appears). Not seen in the
  ROM's own run: a shortcut into that room plays another of its events, where the Darkside appears in blox the same way.

**Saves** go both ways: the port's saves load on the DS (every script starts from one); the ROM's saves of `awakening.txt` and
`traverse.txt` load in the port and play on to the same pictures. They differ only in play time, counters, munny and prizes, and digests.

**Speed.** A turn of the main loop takes two VBlanks on both: 29.9 a second in fields, battles, system sectors, menus, turn battles
and the shooter. The DS drops up to 1 % of its turns in fields (29.5-29.9); the port none.
The headless fast clock counts 1,120,380 bus cycles a VBlank, twice the DS's 560,190, so what goes by the tick runs twice as fast against
the frames in the play tests: the play time (`traverse.txt`: 6:16, the DS 3:19), movies, sound. The host clock (real play) is right. The
input scripts were walked that way and break from `first_battle.txt` on with the right one, so it stays; `KHR_FAST=2` gives the DS's.

**Sound** (`KHR_FAST=2`; title music, First District, a swing and the portal's window, a system sector with a fight): pitch the same
(0 cents, steps of 5), tempo the same (no drift of 10 ms over 4 to 17 s), each side within 0.25 dB, the balance within 0.5 dB up to 2 kHz.
Above 4 kHz the port is 2 to 3 dB brighter: undecided (how each fills in between samples; the DS mixes at 32.7 kHz).

**The ground mover's byte** (query + 0x3e at the first call of `CollWorld_FindHit_020351cc` in `MoveActorAndSnapToGround_02037870`; stack
offset checked with `tools/romdis.py`: the query is at sp + 0x380 and the only store to sp + 0x3be, at 0x02037d44, comes before the second
call). Logged on the DS with `tools/dsprobe.py`, stretches in which the script did not stand waiting:

| Play | calls | 0 | 6 | 3 | 255 | other |
|---|---|---|---|---|---|---|
| `awakening` (fields, the first battle) | 5,138 | 5,118 | 2 | | 13 | 5 |
| `traverse` (Second District, its fights) | 3,947 | 3,905 | 7 | | 34 | 1 |
| `traverse8` 8,900-18,000 (slider and pair blox) | 3,839 | 3,566 | 222 | 49 | | 2 |
| `traverse14` 4,200-10,700 (a sector) | 2,454 | 2,186 | 225 | 38 | | 5 |
| `traverse12` (blast blox) | 2,171 | 1,789 | 378 | | | 4 |
| `avatar4` 3,200-7,560 (floor 9) | 2,142 | 1,834 | 281 | 27 | | |
| `traverse16` to 63,190 (nearly all the shooter's three stages) | 16,751 | 15,131 | 3 | | 1,534 | 83 |
| `traverse9` to 11,573 (the side-scrolling stage 1, played more than once) | 9,202 | 5,918 | 2 | | 3,278 | 4 |

- 6 comes in stretches, on the ground and in the air alike; 255 for 34 turns in a row while climbing a slope; it is what other code left
  there, and standing, walking or jumping does not decide it.
- its reader is not `SweepMoverWallHit_02034488` but `ResolveCollisionTreeContacts_01ffb4f8` (ITCM, 0x01ffbf50), and only at a moving target
  (a sliding or pushed blox, a lift). There it was

  | | 0 | nonzero |
  |---|---|---|
  | system sectors and fields: `traverse8`, `traverse12`, `avatar4`, `traverse14`, `traverse` | 1,395 + 563 + 130 + 77 + 12 | 76 + 49 + 3 + 0 + 0 (all 6) |
  | the shooter: `traverse16` | 679 | 14 |
  | the side-scrolling stage: `traverse9` | 1,627 | 544 (255) |
- so the port's 0 is the commonest value, right 87 times in 100 where it counts (94 in sectors, 98 in the shooter, 75 in the
  side-scrolling stage), and no fixed value is right every time.
- the pictures the 0 changes: `traverse14` 5970 is the same place on the ROM and `traverse16` 42000 the same scene, but both runs had
  already parted in fights (other SP, other scores), and `avatar4` stops at 8358 with an enemy left, so none of them says which value drew them.
