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
without) ran 731 of 752 places to their end; a later look found many of those paused, or held in the dark ("Blank screens"), so read
"ran" and not "played". With that corrected 634 places play on, 93 stay dark, 3 end in a scene, a movie or a shop that did not open, and 22 stop.
The stops are the 21 of the first sweeps and 500:22 at step 13, and are **states the game does not make**, by
the scripts themselves: a hub room given an event without the flags that go with it runs off the end of its script (500:40
events 8, 9, 10, 14; 800:40 events 18, 20, 22, 30, 36), or an event finds no actor or object that an earlier step makes (300:2
step 19; 500:21 at every step; 500:30 and 500:40 events 19 and 20; 600:1 step 8; 800:40 event 28). 500:21 and 500:22 were also reached the
story's way (events 7 and 8 at step 6) and are fine there: at step 13 the script does not make Iago, whom the event then looks for; for the rest the reading rests on the scripts and on where they stop, not on such a run.

Besides: random menu and touch runs over every main menu page and the Avatar Menu, all deck commands (88) and 15 finish
commands with as many Keyblades, a lost turn battle and its Retry, the nine unlocked movies to their ends, the ending.

## Fights: `tools/fights.py`

    python3 tools/fights.py --save S [--only behemoth ...] [--markdown]

starts every boss and forced fight at the story's step (`KHR_GOTO`), plays it with cheats, warps to the enemies and a button
mash, and reads from the traces whether the trigger that ends the fight fired, what the story did next and whether Sora moved
under the buttons afterwards. All of them end and the game goes on. **Not fair play:** Sora loses no HP and hits 50 times as hard,
`fight` warps put him behind his enemy, and in Hollow Bastion, where he has no Keyblade, `KHR_HIT` deals the damage (Entrance Hall
to Riku). So the table shows that each fight's end and what follows it work, not that a player can win it. Of the Coliseum's first round
in Castle Oblivion the only end is its clock.

| Fight | Room, step | Won (end trigger, frame) | What followed | Sora moves after |
|---|---|---|---|---|
| Darkside, three rounds | 100:6, 14 | e0b 9891, e1b 11239, e2b 15253 | step 16, room 6, step 17, room 6, step 18, room 6, room 97, room 96 | yes |
| Guard Armor | 200:34, 38 | end_boss 8844 | step 39, room 34, room 40, a scene, room 97, room 99, step 1, room 40 | yes |
| The Trickmaster, first stage | 300:30, 10 | end_boss 2770 | step 11, room 30, step 12, room 31 | yes |
| The Trickmaster, second stage | 300:31, 14 | end_boss 2770 | step 15, room 31, step 16, room 32 | yes |
| The Trickmaster, last stage | 300:32, 18 | end_boss 2770 | step 19, room 32, room 40, a scene, room 97, room 71, step 1, room 98 | yes |
| Cloud, Layer 03 | 400:3, 7 | clo_end 5729 | step 9, room 98, a scene, room 3 | yes |
| Cloud, Layer 04 | 400:4, 10 | clo_end 11505 | room 98, a scene, room 4 | yes |
| Cerberus, then Hades, Layer 05 | 400:5, 12 | cer_end 10348, had_end 12721 | step 14, room 98, a scene, room 5, step 15, room 98, a scene, step 44 | yes |
| Rock Titan, Layer 15 | 400:15, 25 | roc_end 9409 | room 98, a scene, step 27, room 15 | yes |
| Behemoth, Layer 25 | 400:25, 36 | beh_end 8752 | room 98, a scene, step 38, room 25 | yes |
| Ice Titan, Layer 30 | 400:30, 42 | ice_end 9830 | room 98, a scene, step 44, room 76, room 98, a scene, room 97, room 1 | yes |
| Agrabah, the Alley | 500:4, 2 | btl_end1 4574 | room 40, a scene, step 5, room 4 | yes |
| Jafar, Lamp Chamber | 500:10, 18 | btl_end1 4800 | room 10, room 40, a scene, step 21, room 10, room 40, a scene, step 21 | yes |
| Jafar as a genie, Keyhole | 500:30, 22 | ev_boss1 5378, end_boss 7080 | step 24, room 30, step 25, room 40, a scene, room 30, step 26, room 40 | yes |
| Hollow Bastion, Entrance Hall | 600:7, 3 | btl_end 13303 | room 40, a scene, step 5, room 7, step 6 | yes |
| Hollow Bastion, Great Crest | 600:13, 13 | btl_end 27730 | room 40, a scene, room 14, step 15 | yes |
| Pete, first | 600:16, 16 | ed_pet1 11554 | room 16, step 18, room 40, a scene, room 16, step 19, room 16, step 20 | yes |
| Pete, second | 600:16, 17 | ed_pet2 12304 | room 40, a scene, room 16, step 19, room 16, step 20, room 16, step 21 | yes |
| Riku, first | 600:16, 18 | ed_riku1 12154 | room 16, step 20, room 16, step 21, step 22, room 16, room 97, room 40 | yes |
| Riku, second | 600:16, 19 | ed_riku2 12154 | room 16, step 21, step 22, room 16, room 97, room 40, a scene, room 21 | yes |
| Riku, third | 600:16, 20 | ed_riku3 12454 | step 22, room 16, room 97, room 40, a scene, room 21, step 1 | yes |
| Inside Riku's data | 700:22, 9 | btl_end 7848 | step 10, room 40, a scene, step 10, room 21, step 11 | yes |
| The Dragon | 700:24, 11 | btl_end 9880 | step 12, room 24, step 13, room 24, room 40, a scene, step 13, room 15 | yes |
| Sora's Heartless, first | 700:26, 14 | dead_dsi 25485 | room 40, a scene, room 26, step 18, room 26, step 19, room 26, step 20 | yes |
| Sora's Heartless, second | 700:26, 17 | dead_so1 8808 | room 26, step 19, room 26, step 20, room 26, room 40, a scene, step 21 | yes |
| Sora's Heartless, third | 700:26, 18 | dead_so2 8966 | room 26, step 20, room 26, room 40, a scene, step 21, room 26, step 22 | yes |
| Sora's Heartless, fourth | 700:26, 19 | dead_so3 9214 | room 26, room 40, a scene, step 21, room 26, step 22, step 23, room 26 | yes |
| Sora's Heartless, last | 700:26, 21 | dead_sha 8794 | step 23, room 26, room 40, a scene, room 97, room 95, room 90, step 1 | yes |
| Agrabah, the Gauntlet's lift, three waves | 500:9, 17 | ele_btl1 6054, ele_btl2 7612, ele_btl3 8566, ele_end1 10736 | room 9, room 10, step 20, room 40, a scene, room 10, room 40, a scene | yes |
| Castle Oblivion, Destiny Islands | 800:1, 2 | dead_en1 5499 | room 1, room 40, a scene, room 96, room 40, a scene, step 3, room 8 | yes |
| the same, second wave | 800:1, 2 | dead_en2 5771 | room 40, a scene, room 96, room 40, a scene, step 3, room 8, step 4 | yes |
| the same, Tidus | 800:1, 2 | dead_tid 5407 | room 40, a scene, room 1, room 40, a scene, room 1 | yes |
| Castle Oblivion, Traverse Town | 800:2, 4 | btl_end1 5333 | room 2 | yes |
| the same, last | 800:2, 4 | btl_end2 5649 | room 2 | yes |
| Castle Oblivion, Coliseum, first round (30 s; ends on time) | 800:40, 8 | t_over1 8049 | room 40, a scene, room 4 | yes |
| the same, second round, in 30 s | 800:40, 8 | btl_end1 6603, btl_end2 6983 | room 4, room 40, a scene, room 4, room 40, a scene, room 4, step 9 | yes |
| the same, third round, five waves | 800:40, 8 | btl_end3 7324 | step 9, room 40, a scene, room 8, step 4, room 40, a scene, room 8 | yes |
| Castle Oblivion, Hollow Bastion | 800:6, 12 | btl_end2 10355 | room 40, a scene, room 7 | yes |
| Roxas | 800:9, 14 | end_rox 5901 | step 15, room 9, room 40, a scene, room 8, step 16 | yes |

What looked like a fight without an end was the way in every time, never the port:

- **The wrong step.** A room's script makes the trigger that ends a fight only at the step the story has there. The play test
  `olympus2` came to the Behemoth at the save's own step and stayed white after the win; from step 36, with Hercules's and
  Cloud's HP (which joining sets), the scene follows. `bastion2` came to Riku at step 21, after the scene that starts his last
  round: black. It now starts at step 20.
- **START.** The presses that skip a movie paused the game when they fell into the field: the Trickmaster's first two stages
  "stalled" under PAUSE.
- **Warps during an event.** Jafar's second stage begins with an event that waits for Sora to stand
  (`TryFinishIntroSequence_02088384`); a warp every 150 frames kept him falling.
- **Castle Oblivion's Wonderland** has a battle (`pop_en`) that needs session bits 0x38c3 to be 2. No script of the game writes 2 there,
  and no code names the bits: left over. Set by hand it crashes (its trigger looks at blox that this variant of the room lacks).

`python3 tools/roomscript.py AREA:ROOM` lists a room's script; the steps and bits in `fights.py` come from there.

## Blank screens

`tools/blankcheck.py` looks at a picture every 200 frames of each play-test script and names every stretch over 600 frames in which
both screens are one colour; `tools/areasweep.py --blank` does so for each place. Of the play-test scripts only `olympus2` and `bastion2`
had one (above); now none has. In the sweep 93 of the 752 places stay
dark; none is a fault of the port:

- **86 places** are rooms entered by `KHR_GOTO` at a step without an opening event. The room's script enters field mode with
  door type 3 (`02:02 .. 3`): "stay dark, an event will light the screen" (`ResumeFieldFromMenu_020ba7dc`), and has the event only for the
  step the story comes with. Most are Olympus's Layers 06 to 29: each has its event at its own step and at 45, and is dark
  at the steps beside them, which the sweep tries too.
- The other seven are **scenes of a hub room at the save's step instead of the story's**, which lead to such a room: with the right step
  Destiny Islands' events 5, 10 and 11 (steps 5 to 8, 11, 11; room 3 with
  event 5 is the same scene's place), Wonderland's 2 (step 2) and Hollow Bastion's 10 (step 16) go on
  lit, and Agrabah's 21 and Olympus's
  23 do after the genie and Cerberus (the fights above). Agrabah's event 2 opens the merchant's shop behind the dark screen;
  at the town gate, where the jump leaves Sora, the gate's trigger fires in the same frame and cancels it. With Sora elsewhere the shop
  opens, closes and the field is back.

Two faults of the sweep itself came to light: a run could spend its time under PAUSE, and a room entered while the last one's
opening event was still due (session bit 0x3309) held Sora for ever. Both had counted as "ok". `KHR_GOTO` now clears that bit, and a run in
which Sora never moves is tried again with one START more and else reported as `still`.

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
