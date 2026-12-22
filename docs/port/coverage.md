# Coverage: what of the game has run natively

Which of the ROM's functions the native build has ever entered, how that is measured, and how the runs that
reached them were made. Branch `coverage`, 2026-12-22, decomp us-abi2 6ef5a07b5.

| | Functions entered | Code bytes entered |
|---|---:|---:|
| Before (the play-test chain to `traverse17.txt`) | 6,568 of 10,603 (61.9 %) | 59.0 % |
| The play-test chain now (48 scripts, `avatar1`-`6` among them) | 8,136 of 10,603 (76.7 %) | 77.4 % |
| With the sweeps and random runs below | 9,346 of 10,603 (88.1 %) | 92.0 % |

"Entered" is per function: a function that ran once may hold branches that never did. Mark files and pictures are
game data and stay under `build/`.

## Measuring: `KHR_COVERAGE`, `tools/coverage.py`

    python3 tools/coverage.py table                                  # after each build: build/linux/link/coverage.txt
    KHR_COVERAGE=build/cov.bin build/linux/khrevita <rom>            # any run; files add up over runs and builds
    python3 tools/playtest.py --coverage build/chain.bin             # the whole chain
    python3 tools/coverage.py report build/*.bin --missing 40        # by module, and the largest functions never entered

`port/host/linux/coverage.c` puts a breakpoint on the first byte of each function of the ordinary binary; the first
call removes it and marks the function. There is no instrumented build, frames and saves are the same, and a run that
crashes keeps its marks. The table must belong to the binary: a table from another build puts breakpoints into the
middle of instructions, and the run crashes in odd places (it happened once here).

## Reaching places: `KHR_GOTO`, `tools/areasweep.py`

`KHR_GOTO` (`docs/port/input_scripts.md` "Going to a room") starts any room of any world at any step of its story.
`tools/areasweep.py` reads the room scripts' list from the ROM and gives each place a run of its own:

    python3 tools/areasweep.py --save S --steps                      # 752 places: rooms x story steps, and every event
    python3 tools/areasweep.py --save S --areas 500:40e4 600:2@11    # Agrabah's event 4; the Waterway at step 11
    python3 tools/areasweep.py --save S --steps --style random --seed b --env KHR_CHEAT=

It prints how each run ended and where. The two full sweeps with random buttons (one with cheats and a full deck, one
without) end well in 731 of 752 places. The other 21 are the same in both and are **states the game does not make**, by
the scripts themselves: a hub room given an event without the flags that go with it runs off the end of its script (500:40
events 8, 9, 10, 14; 800:40 events 18, 20, 22, 30, 36), or an event finds no actor or object that an earlier step makes (300:2
step 19; 500:21 at every step; 500:30 and 500:40 events 19 and 20; 600:1 step 8; 800:40 event 28). 500:21 was also reached the
story's way (event 7) and is fine there; for the rest the reading rests on the scripts and on where they stop, not on such a run.

Besides: random menu and touch runs over every main menu page and the Avatar Menu, all deck commands (88) and 15 finish
commands with as many Keyblades, a lost turn battle and its Retry, the nine unlocked movies to their ends, the ending.

## Never entered

| Module | Functions entered | of | Code bytes entered | of | Bytes not entered |
|---|---:|---:|---:|---:|---:|
| arm9 | 2138 | 2572 | 87.2 % | 335188 | 42754 |
| ov001 | 1941 | 2095 | 96.2 % | 246236 | 9310 |
| ov015 | 199 | 256 | 86.6 % | 56012 | 7500 |
| ov020 | 0 | 49 | 0.0 % | 7230 | 7230 |
| ov104 | 6 | 57 | 5.0 % | 7136 | 6776 |
| ov056 | 81 | 112 | 73.4 % | 21230 | 5654 |
| ov013 | 76 | 110 | 84.3 % | 34164 | 5348 |
| ov041 | 237 | 257 | 93.5 % | 77600 | 5066 |
| ov059 | 149 | 165 | 89.5 % | 35178 | 3682 |
| ov076 | 141 | 168 | 90.3 % | 36378 | 3544 |
| ov032 | 131 | 144 | 85.3 % | 23238 | 3414 |
| ov022 | 110 | 126 | 82.4 % | 18846 | 3314 |
| ov075 | 139 | 160 | 93.9 % | 53604 | 3282 |
| ov036 | 188 | 215 | 92.3 % | 36686 | 2828 |
| itcm | 109 | 127 | 91.3 % | 31146 | 2710 |
| ov010 | 30 | 49 | 59.8 % | 6122 | 2458 |
| ov052 | 134 | 143 | 95.2 % | 44060 | 2100 |
| ov029 | 0 | 24 | 0.0 % | 1916 | 1916 |
| ov021 | 468 | 489 | 96.8 % | 56886 | 1842 |
| ov087 | 49 | 58 | 89.9 % | 14864 | 1500 |
| ov077 | 98 | 109 | 93.9 % | 24174 | 1470 |
| ov086 | 42 | 48 | 90.4 % | 13876 | 1332 |
| ov095 | 48 | 54 | 89.6 % | 11252 | 1168 |
| ov002 | 206 | 232 | 97.5 % | 39092 | 980 |
| ov097 | 54 | 61 | 93.1 % | 12962 | 892 |
| ov058 | 61 | 65 | 95.4 % | 17484 | 800 |
| ov004 | 37 | 41 | 93.3 % | 10184 | 684 |
| ov054 | 15 | 18 | 87.1 % | 5236 | 676 |
| ov044 | 22 | 36 | 83.9 % | 3646 | 586 |
| ov093 | 82 | 88 | 97.3 % | 20800 | 552 |
| ov011 | 24 | 27 | 85.8 % | 3096 | 440 |
| ov073 | 88 | 91 | 98.1 % | 21966 | 414 |
| ov039 | 127 | 131 | 97.3 % | 15430 | 412 |
| ov040 | 48 | 55 | 94.6 % | 7316 | 394 |
| ov017 | 143 | 149 | 97.6 % | 16304 | 386 |
| ov089 | 23 | 25 | 93.7 % | 5620 | 356 |

What the largest gaps are:

- **ov020** (stacked panels): loaded in place of ov016 only when session bit 0x3ee4 is set. No room script and no code
  sets that bit by name: most likely left over. **ov029** (session state 3): no script asks for state 3 and nothing else
  sets it (its installer was bound to the wrong overlay, patched all the same).
- **ov104**: DS Protect, answered by the runtime. **itcm, arm9**: SDK routines the runtime replaces or no title of the
  game's kind uses (soft float, sleep mode, wireless data sharing, NNS G3D's projection maps, blended joint animations),
  a few collision pairs (capsule-capsule, segment-segment), the 1D OBJ text canvas.
- **ov015, ov002, ov013**: Tag Mode's exchange with another DS, and taking floors out of the Avatar Sector's list.
- **ov041**: a team attack (Team Blast), an item used, a revival and a retreat in a turn battle. **ov059**: the shooter's finisher
  and sweep. **ov056**: projectiles of commands not seen to fire. **ov010, ov032**: a special strike and a moving group's formation.
- **ov076**: fusing two commands in the Command Matrix. **ov075**: one cursor routine and the volume slider.
