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

`KHR_FAST=1` counts 1,120,380 bus cycles a VBlank, twice the DS's, so what goes by the tick (play time, movies, sound) runs
twice as fast against the frames; the scripts were walked with it. `KHR_FAST=2` is the same clock at the DS's 560,190
(`docs/port/oracle.md`); scripts with movies or events timed by the tick play differently on it.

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

The stylus: `FIRST-LAST TOUCH@X,Y` holds it on a dot of the lower screen, `TOUCH@X,Y>X2,Y2` draws it from one dot to the
other over the step (scratch cards). The panel answers from half a second before a script's first such step.

Any number of steps (`port/render/khr_script.c`; the limit of 512 is gone). A file may include another:

    include PATH [OFFSET]

adds PATH's steps (relative to the including file's folder; nested up to 8 deep) with every frame number moved by
OFFSET (negative allowed: a step moved wholly before frame 0 is dropped, a periodic one cut at 0 keeps its phase).
A leg found by a search at frames 0.. can so be placed anywhere; `# shot` lines in an included file are not seen by
`tools/playtest.py`. Tests: `build/linux/script_test` (`ctest`).

Keys from the script are added to the host's (keyboard/controller)
in a window, after the settings menu's chord handling (the game gets them as they are).

`KHR_HOST_INPUT` takes the same format for the player's buttons: they go through the same path as the host's
(Start at once, Select held back for the settings menu's chord, the menu's own keys while it is open), also
headless. Its numbers count host polls: the frame number until the settings menu first opens, then also one per
poll of the open menu (every 16 ms) and one as it closes. It also knows the right stick's four directions, `RS_UP RS_DOWN
RS_LEFT RS_RIGHT` (the shortcuts, docs/port/layouts.md "Shortcuts"; in `KHR_INPUT` they do nothing), and both sticks: `RS@X,Y` and `LS@X,Y`, or
`RS@X,Y>X2,Y2` from one place to the other over the step (-128 to 127, y down). Its `TOUCH@X,Y` is a
finger on the 960x544 picture, mapped by the layout as on the console. With `KHR_MENU_DUMP=N,...` the picture with the menu is
written at those polls (`menu_<N>.ppm`; docs/port/layouts.md "Settings menu").

`KHR_PHOTO=FRAME:POLLS[+FRAME:POLLS...]` opens photo mode at those frames, moves its camera at random for so many polls and leaves
(docs/port/layouts.md "Photo mode"); a live session's `photo POLLS` does it at once. `KHR_TRACE_PHOTO=1` prints the stage's kind of camera as it is asked for, and each change of its line of help. Leaving, the log says when the last picture
still had originals that a mod's textures were to replace (with `KHR_MODS_THREADS=1`: the camera has to stand still for a while, a `photo` hot key in `KHR_HOST_INPUT`).

## Checked-in scripts (`tools/input/`)

Only frame ranges and keys: no game data.

| Script | What it does |
|---|---|
| `newgame_to_field.txt` | blank save, NEW GAME, the opening and Disney Castle movies skipped with START, the opening scene's dialogue advanced with A; the first field runs from about frame 8,500 |
| `first_battle.txt` | a new game through the Station of Awakening's events: the centre, the sword taken (Yes), the shield given up (Yes), the form confirmed (Yes), Disney Castle, the rainbow stair and the Shadows' cutscene, to the battle field at ~21,080; then the first battle: tutorials, 400 frames standing still (two hits taken), attacks through the Shadow waves, a level up and the main menu tutorial (~26,600; the Level Up chip install from the main menu is not scripted) |
| `awakening.txt` | `first_battle.txt`, then the main menu (START), the Stat Matrix and its tutorials, the Level Up chip installed (LV 2), back to the field, the save point (from where the battle leaves Sora, (1.2, 1.4)), a save in slot 1 (~30,260: the save file is written), the door opened with the Keyblade, the Destiny Islands title card (~31,800), Sora's lines and the Destiny Islands field (~34,800) |
| `continue_awakening.txt` | with a copy of the save `awakening.txt` writes as `KHR_SAVE`: CONTINUE, slot 1, Yes, the save point (~2,350), the door, Destiny Islands (~3,600) and its field (~6,500): the same place |
| `islands.txt` | with a copy of the same save: `continue_awakening.txt`, then Destiny Islands: Selphie's five bug blox smashed, Wakka's event, the pier and stone blocks to the special block ("Obtained HP +2", ~10,800), the HP +2 chip installed in the Stat Matrix (~13,400, "Learned Scan."), Wakka again ("Track down Tidus!", ~14,950); the shack's deck (the stranger, ~15,750), the portal in its wall (~18,300), the system sector's two floors (floor 2 by spawn group, level by level, ending in a corner) and rewards (~18,500-30,000), the bridge to the paopu islet, Tidus and his battle (~32,600-35,890), the Secret Place (~38,590: the stranger, the keyhole), the Darkside (~45,600-80,000, attacking and jumping), Traverse Town's First District (~89,300), the walk to the Second District (~90,560) and a save there in slot 1 (~92,260) |
| `traverse.txt` | with a copy of the save `islands.txt` writes: CONTINUE at the Second District's save point, north to Huey (~3,700), the Shadows and the Large Body waves (~4,100-10,280), "Head to the alleyway!", the door on the plaza's west wall (~12,364), the Alleyway ("Find Dewey and Louie!") and a save at its save point in slot 1 (~13,540) |
| `traverse2.txt` | with a copy of the save `traverse.txt` writes: CONTINUE at the Alleyway's save point, north up the walkway's east side ("I'm right here!"), a bug blox and the ledge (trigger `ev_vo3`, "Hey, over here!", ~3,068), the raised walkway, Dewey's event, "Go after Dewey!" (~4,550), back down to the walkway (~4,950), out through the Alleyway's door to the Second District (~5,384), Dewey's event, a fight (~6,140-9,146, circling and attacking), Dewey's events ("Find the backdoor!", ~10,565), up the stairs and the walkway to the north terrace and a save at the Second District's save point in slot 1 (~12,150) |
| `traverse3.txt` | with a copy of the save `traverse2.txt` writes: CONTINUE at the Second District's save point, down to the ground, the strange portal by the west building (~3,500, Yes), its system sector (one floor: a tower of eight blox that walks the floor, worn down by circling and attacking, ~4,000-23,500 (~14,800 before the x86 build moved to SSE floats; the script attacks to 27,000 and then walks into the room's east corner, wherever the fight left Sora), a ledge grab onto the terminal's platform, "Exit this floor?", the rewards redeemed for EXP, Dewey's event ("Take Dewey back to Cid's place!", ~31,120) and a save at the same save point in slot 1 (~33,040) |
| `traverse4.txt` | with a copy of the save `traverse3.txt` writes: CONTINUE at the Second District's save point, through gate02 to the First District's upper terrace (~2,600), down to the ground, the Third District's door (gate08, "Huh? The door won't open.", ~4,300) and a townsman's hint, Cid at his counter on the plaza (Talk ~5,640: Cid, Dewey and Huey, "Search the Third District for Louie!", ~8,000), back up to gate02, walled off by a glitch (trigger `blockage`, "Find the backdoor!", ~9,300), down to the First District's save point and a save in slot 1 (~10,780) |
| `traverse5.txt` | with a copy of the save `traverse4.txt` writes: CONTINUE at the First District's save point, up to the terrace's door (the backdoor, a strange portal, ~3,070), its system sector: floor 1 (Shadows, two bounce blox to the top and its bug baddie, the terminal, ~3,650-6,340), floor 2 (Shadows and a Soldier, the ghost blox staircases timed to their cycle, the top's bug baddie, the terminal, ~6,600-9,290), floor 3 (~9,700-15,720: the south staircase of blox, a high jump, the ghost blox column to the y 12 level, the y 9 platform of blox and two groups on the y 12 level), the terminal, the rewards (redeemed for EXP), the First District ("Search the Third District for Louie!", ~18,000) and a save at its save point in slot 1 (~19,470) |
| `traverse6.txt` | with a copy of the save `traverse5.txt` writes: CONTINUE at the First District's save point, gate01 to the Second District (glitch blocks), over the walkway's west railing to the plaza, gate03 to the Third District (~5,100), trigger `go_ev600` ("Louie! Are you there?", "Defeat the Heartless!"), the first wave (Soldiers, attacking in place, ~6,300-9,900), the second wave (the Large Body and Red Nocturnes, circling while attacking, ~9,900-12,900), the stranger ("Follow the stranger!"), gate07 to the Second District ("There he is!"), the First District ("Find the backdoor!", ~14,880) and a save at its save point in slot 1 (~15,340) |
| `traverse7.txt` | with a copy of the save `traverse6.txt` writes: CONTINUE at the First District's save point, south to the strange portal at the plaza's north end (~2,850), Examine and Yes (~3,140), its system sector (stage 6, a board of four rooms; "Defeat all the bug baddies in the room!", "ENEMIES 0/3"): room 1's Shadows (~4,000-5,700) and its y 3 level's bug Large Body (~6,090-9,460, jumping and attacking while circling with rolls; "1/3"), gate01 to room 2 (group 2 by the entrance, ~10,040-10,760), its west door to room 3 (~11,500), the Shadows at its north door (~12,440), the ladder to its y 5 level and the last two bug baddies (~13,660, "3/3", "Terminal open!"), back through room 2 (a jump and a ledge grab onto the entrance platform) to room 1's terminal (~15,540), the rewards (redeemed for EXP), the First District ("Go see Cid!", ~17,250) and a save at its save point in slot 1 (~17,870) |
| `traverse8.txt` | with a copy of the save `traverse7.txt` writes: CONTINUE, Cid at his counter (~2,660-4,160, "Find Louie!"), the terrace's gate01 to the Second District (~4,815, trigger `pop_dbg1`: glitch blocks), the walkway over its bug blox, south over the glitch blocks to trigger `pop_dbg2` ("Is somebody...", "Find the backdoor!", ~7,600), up the glitch blocks by the plaza's west wall into its alcove and the stair lane, the strange portal (-20.0, 4.0, -13.5) (~8,700), its sector's floor 1 (slider blox, ~8,900-12,380), floor 2 (pair blox: two pairs pushed together into prize blox, the second freeing a grey column so Sora walks under it through the wall; the north-west levels up to the y 14 top, three bug Soldiers, the link, ~12,500-17,700), floor 3 (the slider to the y 4 level, a bounce blox, the moving metal platform, eight bug baddies in four spawn groups, the ladder, the terminal, ~17,800-25,940), the rewards (redeemed for EXP), the repaired Second District, the floating metal blox to the roof, Louie ("Obtained Blizzard.", "Take Louie back to Cid's place!", ~30,660) and a save at the Second District's save point in slot 1 (~32,450) |
| `traverse9.txt` | with a copy of the save `traverse8.txt` writes: CONTINUE, gate02 to the First District (trigger `boss`): the stranger, Louie, the Mystery Pieces and the Keyhole (~2,600-5,300); the side-scrolling stage 1 (to trigger `end` ~20,980), stage 2 (the large Heartless rolled and jumped round, ~24,850; the climb to trigger `scr1`, ~26,300; the rooftops; the goal's waves, ~36,550), stage 3, the Terminus (Wind Spin kept) and the Guard Armor (~39,620-55,200), "World complete!", Wonderland's Clearing to "Retrieve the Inkling!" (~69,500), the Inkling on a stack of blox in the south-east corner, Alice ("Find more Inklings!", ~74,490) and a save at the Clearing's save point by the north gate in slot 1 (~75,230) |
| `traverse10.txt` | with a copy of the save `traverse9.txt` writes: CONTINUE, gate08 to the Hedge Maze (~2,530), past the Card Soldiers (`tools/sneak.py`) to the Ace of Spades in the north-east (~4,650-5,420), an Inkling in the north-west corner (02/15, ~6,440), the north gate to the Bizarre Room (~7,240), the Large Body (~8,600-11,946; `tools/flank.py` then `tools/fightsearch.py`), the red liquid (Sora grows, ~13,370), the Doorknob ("Find the backdoor!", ~15,080; the walk kept out of the spawn groups' radii with `tools/walk.py`) and a save at the Bizarre Room's save point in slot 1 (~15,580) |
| `fair1.txt` to `fair6.txt` | (no cheats, no warps) from the save of `traverse10.txt`, one after the other: the rest of Wonderland on foot, to a save in Olympus Coliseum's Vestibule; a save after each. Made with `tools/fairbot.py` |
| `fair7.txt` to `fair14.txt` | (no cheats, no warps) Olympus Coliseum's Layers 01 to 05 and Agrabah as far as the first catch of Iago; `fair14.txt` runs out of time and saves nothing |
| `fair15.txt`, `fair16.txt` | (no cheats, no warps; `KHR_FAST=2`, the DS's clock) from the save of `fair13.txt`: the Plaza's merchant and a save (~8,260); the whole hunt for Iago, the Cave of Wonders' entrance and a save (~24,820) |
| `fair17.txt` to `fair19.txt` | (the same) the Stat Matrix's processors linked, the entrance's system sector, the Hall of Beginnings and a save (~46,740); the second sector's three floors, the Hall again and a save (~103,360); the Gauntlet to the Moogle and a save (~10,550) |
| `fair20.txt` | (the same) from the save of `fair19.txt`: the lift, Jafar, the Keyhole, the genie's first stage and the start of his second (~50,960; no save) |
| `fair21.txt` | (no cheats, no warps in it, but from the save of `traverse28.txt`, which has both) Hollow Bastion on foot: chips, potions, the castle doors, the lift, the Waterway's first pair of switches (~16,270; no save) |
| `traverse11.txt` | (cheats, warps) from the save of `traverse10.txt`: the backdoor on the table, System Sector A's entry room and bug room, the terminal, the rewards, the Doorknob and a save in the Bizarre Room (~9,580) |
| `traverse12.txt` | (cheats, warps) the Hedge Maze's backdoor and its sector's two floors (blast blox, the Core Blox), the Lotus Forest and a save there (~10,040) |
| `traverse13.txt` | (cheats, warps) the Aimless Path, the Tea Party Garden's fight, the White Rabbit, two Inklings and a save there (~8,120) |
| `traverse14.txt` | (cheats, warps) the Aimless Path's backdoor, System Sector C's three floors, the White Rabbit's list and a save in the garden (~15,720) |
| `traverse15.txt` | (cheats, warps) the Clearing, the Rose Garden and the last Inklings (16/16), and a save in the Bizarre Room (~8,820) |
| `traverse16.txt` | (cheats, warps) Alice's lists, the Queen's Castle, the Keyhole's three shooter stages, the Trickmaster, the world's end, and a save in Olympus Coliseum's Vestibule (~71,320) |
| `traverse17.txt` | (cheats, warps) the Labyrinth's Layer 01: seven turn battles, Hades, Hercules, the north room (~24,000; no save yet) |
| `traverse18.txt` | (cheats, warps) `traverse17.txt`, then Layer 01's exit and a save in the Save Room (~30,680) |
| `traverse19.txt` to `traverse21.txt` | (cheats, warps) Layers 02 (Hercules), 03 (Cloud) and 04 (Cloud and Hercules), a save in the Save Room after each |
| `traverse22.txt` | (cheats, warps) Layer 05: Cerberus, Hades, the world's end, the movie and a save in Agrabah's Plaza (~18,780) |
| `traverse23.txt` | (cheats, warps) Main Street, the Palace Gates, "Find Jasmine!" and a save in the Plaza (~8,380) |
| `traverse24.txt` | (cheats, warps) the Alley: Jasmine, Jafar and the fight, "Find Aladdin!" and a save in the Plaza (~10,630) |
| `traverse25.txt` | (cheats, warps) the lamp, time stops, Iago caught three times in the green rooms, and a save at the Cave of Wonders' entrance (~29,700) |
| `traverse26.txt`, `traverse27.txt` | (cheats, warps) the cave's two backdoors with their system sectors, the Hall of Beginnings, and a save in each: the Hall (~7,330), the Gauntlet (~22,460) |
| `traverse28.txt` | (cheats, warps) the lift, Jafar, the Keyhole, Jafar as a genie, the world's end, Disney Castle, and a save at Hollow Bastion's Castle Gates (~39,180) |
| `traverse29.txt`, `traverse30.txt` | (cheats, warps; `KHR_HIT` in the hall) the castle doors, the Waterway's switches, Goofy (~15,660), Donald (~7,230), a save at the Castle Gates after each |
| `traverse31.txt` to `traverse34.txt` | (cheats, warps; `KHR_HIT` in the Great Crest) the emblem pieces (~8,190), the Great Crest and the High Tower (~11,360), its switches and backdoor (~24,030), Pete, Riku, the world's end and Riku's data (~25,840), a save after each |
| `traverse35.txt` to `traverse41.txt` | (cheats, warps) the doors of Riku's data, one a script, `traverse39` the Chapel's Riku; `traverse40` the side-scrolling escape and the Dragon; `traverse41` the Data Tunnel and Sora's Heartless to Castle Oblivion (~55,320), a save after each |
| `traverse42.txt` | (cheats, warps) Castle Oblivion's Destiny Islands and a save in the Entrance Hall (~20,020) |
| `traverse43.txt` to `traverse47.txt` | (cheats, warps) Castle Oblivion's Traverse Town, Wonderland, Olympus Coliseum, Agrabah and Hollow Bastion, one a script, each to a save in the Entrance Hall (~10,990 to ~17,010) |
| `traverse48.txt`, `traverse49.txt` | (cheats, warps) Roxas and a save (~12,570); the ending, the credits, the battle report, the clear save and the title screen (~41,420) |
| `traverse50.txt` | (cheats, warps) after the ending: the clear save loaded, Select a World, Traverse Town again and a save there (~4,590) |
| `matrix1.txt`, `shop1.txt`, `quest1.txt` | (cheats, warps) from the save of `traverse50.txt`, one after the other: the Command, Gear and Stat Matrix, config and tutorials (~23,950); the Moogle's shop and Cid's quest (~11,800); a quest in Wonderland to its reward (~18,510), a save after each |
| `score1.txt`, `gameover1.txt` | (warps; `score1` with cheats) from the save of `quest1.txt`: Destiny Islands' Score Attack and Replay Episode (~19,730); a game over, Continue, Load a Game and a save (~12,210) |
| `deck1.txt`, `sector1.txt` | (cheats, warps) from the save of `quest1.txt`: every kind of command and a finish command (~18,880); floor challenges won and lost, an accessory, a save (~22,900) |
| `score2.txt`, `pit1.txt` | (cheats, warps) from `sector1.txt`: two Score Attacks and a save (~24,510); from `traverse27.txt`: a fall and a door at once (~2,580) |
| `olympus3.txt`, `olympus4.txt`, `quest2.txt` | (cheats, warps) from `sector1.txt`, one after the other: Replay Episode of Olympus Coliseum with 15 layers, Layers 01 to 05 (~44,950), Layers 06 to 15, the Rock Titan and the episode's end (~80,600), Phil's quest (~6,150), a save after each |
| `score3.txt`, `score4.txt` | (cheats; warps in the first) from `sector1.txt`: the Score Attacks of Traverse Town (~46,150) and Wonderland (~52,890), a save after each |
| `gauntlet1.txt`, `gauntlet2.txt` | (no cheats, no warps) from `traverse27.txt`: Agrabah's Gauntlet on foot to the barred door (~6,300); a fall into its pit and the room below (~3,530) |
| `olympus5.txt` to `olympus9.txt` | (cheats, warps) from `olympus4.txt`, one after the other: Replay Episode of Olympus Coliseum with 30 layers: Layers 01 to 05 (~46,610), 06 to 15 with the Rock Titan (~40,280), 16 to 20 (~15,980), 21 to 25 with the Behemoth (~15,210), 26 to 30 with the Ice Titan and the episode's end (~38,110), a save after each |
| `score5.txt` | (cheats, warps) from `olympus9.txt`: the Score Attacks of Castle Oblivion (Roxas) and Hollow Bastion Part II (A: the escape and the Dragon, B: the Data Tunnel and Sora's Heartless) and a save (~42,010) |
| `quest3.txt` to `quest16.txt` | (cheats, warps; `quest3` with Scan chips put in the save, all with `KHR_CHEAT=sp`) from `score5.txt`, one after the other: the quests of Destiny Islands (`3`, `4`, `9`), Traverse Town (`10`, `11`), Wonderland (`12`), Olympus Coliseum (`13`) and Agrabah (`14`, `15`), all three of each world; `5` to `8` Replay Episode of Hollow Bastion Part II for four of their items; `16` the 13-floor sector and the Ultima Weapon; a save after each |
| `reports1.txt`, `menus1.txt`, `theater1.txt` | from the same save (edited): the Debug Reports with all trophies' notices; Select a World and "Title Screen" with the soft reset; the title's Theater |
| `finish1.txt` to `finish4.txt` | (cheats, warps, `KHR_GOTO`) eight deck commands each and a finish command: Zone of Ruin, Speed Combo, Spinner Saw, D-Fira |
| `agrabah1`-`3`, `bastion1`, `riku1`, `oblivion1`-`3`, `olympus1` | (cheats, warps, `KHR_GOTO`) one place each of the worlds the chain has not reached; `# env` names the room |
| `olympus2`, `bastion2`, `agrabah4`-`5`, `oblivion4` | (cheats, warps, `KHR_GOTO`; `bastion2` with `KHR_HIT`) a fight each from the story's step to what follows it: the Behemoth, Riku's last round, Jafar as a genie, the Gauntlet's lift with Jafar, Pete against the clock |
| `ending1.txt` | (`KHR_GOTO`) the last movie, the battle report and the clear data's save |
| `avatar1.txt` | with a copy of the save `awakening.txt` writes: the Avatar Menu, Tag Mode alone (a letter a minute asked for), a balloon letter (~11,000), its scratch card by stylus, the Avatar Sector's first floor, a save (~18,050) |
| `avatar2.txt` | the same save with 90 letters put in (`# savedit`): floors 1-3 of the Avatar Sector (~8,900, ~13,500, ~20,100), the rewards, a save (~21,300). Cheats |
| `avatar3.txt` | with a copy of the save `avatar2.txt` writes: floors 4-6 (~24,500). Cheats |
| `avatar4.txt`, `avatar5.txt`, `avatar6.txt` | the `awakening.txt` save with the sector cleared to floor 8, 94, 99: floors 9 and 10 (the wager), 95, and 100 (Data-Riku, the rewards, "Legend"). Cheats |
| `avatar7.txt` to `avatar10.txt` | the `awakening.txt` save edited: three floors on a Saturday at noon (the weekend, daytime and night challenges, ~12,380); floor 25 with a virus and the rewards (~9,730); floor 59 at ten in the evening (~11,240); the 91st letter, a floor removed, a save (~16,550). The first three with cheats and warps |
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

Fights: a script that presses A at fixed frames wins only while the fight goes exactly as it did when
the script was written; any change in the game's state (a fix, as in boot log stop 94) can turn the
fight. Where practical the scripts now (1) attack in patterns that do not depend on where the enemy is
(circling with LEFT then UP while attacking beats the Large Body's guarded front; jumping in the Darkside
fight), (2) keep attacking well past the expected end, and (3) start the walk after a fight by walking
into a wall or corner, so the walk starts at the same place wherever the fight left Sora (the bridge in
`islands.txt`, the System Sector's corner). The trade-off: longer scripts and slower runs, and a walk
that needs a wall nearby; legs that start from where a fight ends still need re-checking after changes.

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

`KHR_WATCH_FROM=<frame>` prints only the writes from that VBlank on; each line names the frame.
Addresses are those of one build: the static arenas move when the link's layout changes.

## Positions for walking scripts: `KHR_TRACE_PLAYER`, `KHR_TRACE_ACTORS`

`KHR_TRACE_PLAYER=N` prints, every N frames in a field, `POS <frame> <x> <y> <z> up <dx> <dz>`:
Sora's world position and the ground direction UP walks (the camera's view; RIGHT walks along
`(-dz, dx)`). The camera can turn as Sora moves, so a long walk is best written in short legs, each
checked with a run: that is how `awakening.txt`'s walk to the save point and `islands.txt` were made.
`KHR_TRACE_ACTORS=1` adds `PLR <slot> <position>` (the player's actor slot and position, host addresses for
`KHR_WATCH`: watching the position's y found the ladder code), `ACT <index> <x> <y> <z> <address>` for the actor registry's slots (people,
blox, objects; a slot keeps its last position when its object goes; the address is for `KHR_WATCH`),
`OBJ <index> type <t> <x> <y> <z>` for the field's scene objects (type 2 is a portal; the system
sector's terminals are type 1), `STG <id> <x> <y> <z> <link word> <address> face <fx> <fz>` for the stage actors (enemies, with the facing the
guard test reads; a
nonzero link word marks the live ones) and `SPW <index> state <s> ... at <x> <y> <z> r <spawn>/<reset>`
for the stage's enemy spawn groups: a group spawns when Sora comes within its radius of its point
(state 7: done). That is how the system sector's last Shadows were found (a group up on the third level).

`KHR_PROBE_FLOOR=<frame>` (with `KHR_TRACE_PLAYER`) prints once, at the first traced frame from that one,
`FLR <x> <z> <y> <frame>` for a grid round the player (x -16..+20, z -70..+10, whole units): the floor height the game's
`QueryStageFloor_020983a0` finds under each point (a ray 14 units down from the player's y + 13; -1 for none).
A text map of it shows a room's levels, ledges and stacked blox: that is how the Alleyway's raised walkway
and the ledge of trigger `ev_vo3` were found. `KHR_PROBE_BOX=x0,x1,z0,z1` sets the grid in world units instead
(a whole room: `-30,30,-30,30`). `KHR_PROBE_Y=<y>` starts every ray at that height instead of the player's y + 13 (a level
more than 14 units below the player: the First District's ground seen from its upper terrace, a system sector's top
floor seen from the bottom). `KHR_PROBE_REPEAT=1` probes again at every traced frame (`KHR_TRACE_PLAYER=N`); the
line's last field is the frame. That is how the ghost blox's timing was read (each shows for 180 of 360 frames).

Several start heights in one run: `KHR_PROBE_Y=1,3,5,...` (one grid each) and `KHR_PROBE_STEP=0.5` (a half-unit grid);
the lines then end with their start height. `python3 tools/levelmap.py <log> <out.png>` draws each cell's top level (and, small,
the lower ones a start inside a solid found), with the mesh's walls when the same run has `KHR_DUMP_MESH`. The mesh has no
ceilings: a level "under" another is the inside of a solid, not a tunnel. That is how floor 2 of the stair lane's sector was
mapped (boot log, traverse8).

## A slow or stopped machine (host clock only)

- `KHR_STALL=<frame>:<ms>[:<every>]`: the game's thread stops that long in that frame's VBlank (and again every so many frames), the sound going on.
- `KHR_SLEEP=<frame>:<ms>`: everything stops, as when the console sleeps.
- `KHR_JITTER=<us>[:<seed>]`: one delivery of interrupts in eight takes up to that much longer, at random.
- `KHR_MOVIE_SLOW=<us>`: each film frame takes that much longer to decode, with delivery points in it.

A film's freeze, before its fix: `theater1.txt` with `KHR_FAST_UNTIL=2100 KHR_STALL=2500:3000 KHR_MOVIE_SLOW=20000`.

## Collision mesh, teleport and free camera (debugging)

- `KHR_DUMP_MESH=<frame>` (with `KHR_TRACE_ACTORS`): once, every face of the stage collision mesh as
  `MFC <kind> <entry ids> n <normal> v <vertices>`. `python3 tools/meshmap.py <log> <out.png> [x0 x1 z0 z1] [--mark x,z]
  [--act FRAME]` draws them from above (floors filled by height, walls as lines; `--act` adds the actor slots as squares).
- `KHR_TRACE_QUIET=1`: the warps below are made, the trace is not printed (on the Vita each line holds the game up for 22 to 35 ms).
- `KHR_TELEPORT=<frame>:<x>,<y>,<z>` puts Sora there at that traced frame (`KHR_TRACE_PLAYER` must be on). Inside a solid he
  is stuck; on a floor he can walk, and the camera follows: a way to look round a place not reached yet, or past a walking
  puzzle. Several warps are joined by `+` (or given as one `# env KHR_TELEPORT=...` line each in a script);
  `<frame>:enemy` lands behind the nearest live enemy, `<frame>-<last>/<period>:enemy` does so every period; `fight` for `enemy`
  does it only while the field runs: an event may wait for Sora to stand, and warps would keep him in the air. Each prints
  `WARP <frame> <x> <y> <z>`.
- `KHR_FREECAM=<x>,<y>,<z>,<tx>,<ty>,<tz>` with `KHR_FREECAM_FROM=<frame>`: the camera looks from the first point at the
  second from that frame on (a port patch in `camera_commit_projection_0202a814`). Set it only after the frames you care
  about: the game's view tests follow the camera, so a run with it from boot plays differently.

Runs with a teleport or a free camera are not play-throughs; scripts that teleport say so in a `# env` line.

## Fights and side-scrolling stages: `KHR_TRACE_HITS`, `KHR_TRACE_HP`, `KHR_TRACE_SCROLL` (debugging)

- `KHR_TRACE_HITS=1`: every strike the player lands (`ApplyHitToTarget_020ac33c`, a debug-hook patch) as
  `STRIKE <frame> pl <player> target <event id> dmg <damage> blocked <0|1> result <bits> hp <hp>/<max> at <x> <y> <z>`
  (the target's HP after the hit, from `GetStageEventTargetInfo_02087960`; `blocked 1` is a guarded hit), and every hit an
  ov052 actor (Sora) takes (`ApplyIncomingHit_020ce2e8`, patch) as `HIT <frame> <actor> pl <player> type <t> at ... hp
  <hp>/<max> ret <0|1> flags <f> result <r> dmg <d>`. Target ids are reused: tell a boss by its maximum HP (the Keyhole's large
  Heartless 95, the Guard Armor 253). That is how stage 2's large Heartless was found beatable (boot log, keyhole).
- `KHR_TRACE_HP=1` (with `KHR_TRACE_PLAYER`): `HPC <frame> <hp>/<max>` whenever the player's HP changes, also for damage that
  does not pass `ApplyIncomingHit` (falls into a side-scrolling stage's pits, 12 HP each; crushes).
- `KHR_TRACE_SCROLL=1` (with `KHR_TRACE_PLAYER`): in the side-scrolling stages, the camera (ov042: x range, follow flags at
  +0x140, the scroll step at +0x11c) and ov030's camera triggers (`UpdateCameraTriggers_020baccc`: x/y crossing, delay,
  scroll step ("orbit" fields), camera mode). A stage scrolls by the step a trigger sets; the field script re-arms dormant
  triggers (`ClearSceneEntry_020bb424`, script command 02:2d) when an event such as a fight's end needs the scroll to go on.

The fights of `traverse9.txt` were found by random searches over input patterns scored from these lines (damage done, HP
left, progress, triggers fired); from `traverse10.txt` on the harness is checked in (below).

## Searching for inputs: `tools/khrun.py`, `tools/fightsearch.py`, `tools/sneak.py`

`tools/khrun.py` runs the game headless from a copy of a save on a script made of an `include` of the script that leads up
to the place and the candidate's steps, to a given frame, and parses the traces (`POS`, `STG`, `STRIKE`, `HPC`, `TRG`, the
mesh dump). Runs go through `tools/container.sh` (or straight in when already inside the container); work files go under
`build/search/` and are removed after each run. Two tools use it:

- `tools/fightsearch.py --save S --include PRE --from F --goal-trigger dead_en1` (or `--goal-gone <max HP>` for a boss):
  a beam search over segments (`--segment` frames, `--trials` random patterns per segment, `--beam` best inputs kept,
  `--jobs` runs at once). A pattern is a few periodic lines: a direction (held, two alternating, or circling), A, and at
  random B (jump), X (the deck command or ability) and Y+direction (roll). The score is the enemy HP taken off since `F`
  (`STRIKE` lines) * 10 + Sora's HP (`HPC`) * 4, with -5000 for a game over and +100000 when the goal trigger fires (then it
  stops). It prints the best input as script lines with a comment per segment. About 3 s a run; 12 at once on the build
  machine. Bizarre Room's Large Body (`traverse10.txt`) was found with it.
- `tools/sneak.py --save S --include PRE --from F --to X,Z [--to ...] --rounds LOG --rounds-from F0`: walks Sora past
  patrolling guards (Wonderland's Card Soldiers: one that sees Sora stops the game with "Halt! Who goes there!?" and sends
  him back to the entrance). LOG is a run (`KHR_TRACE_PLAYER=5 KHR_TRACE_ACTORS=1`) in which Sora stands out of sight for a
  whole round of every guard (the Hedge Maze's entrance); each guard's round is read from it as a closed path. Before each
  leg a run to the current frame gives every guard's position and speed (they walk faster after an Inkling is found; their
  `STG` lines change order and words, so guards are matched by distance), and a space-time search on a half-unit grid in
  5-frame steps finds the quickest way that keeps 3 units from every guard and out of his view (7 units ahead, 50 degrees
  either side, unless a wall of the collision mesh is between), with few turns; one leg (up to 40 frames) is played and the
  search runs again from where Sora really is. The Hedge Maze's walks in `traverse10.txt` were made with it. Without
  `--rounds` it is a plain closed-loop walk on one level.
- `tools/walk.py --save S --include PRE --from F --to X,Z [--box x0,x1,z0,z1]`: a closed-loop walk over a stage's levels.
  One run reads the floor heights on a half-unit grid (`KHR_PROBE_FLOOR`, the highest floor under `--probe-y`) and the
  mesh's thin walls; the search allows steps up of 0.4 (slopes), jumps up to 2.6 (Sora's held jump rises 2.0; a ledge
  grab does the rest; B is held from just before the edge) and any drop. Only top floors are seen: a place under a table
  or a platform is out of its reach. The system sectors' walks between spawn groups in `traverse10.txt` were made with it.
- `tools/flank.py --save S --include PRE --from F [--goal-trigger dead_en1]`: fights one guarded enemy (a Large Body) from
  behind. Every leg (20 frames) it reads the enemy's position and facing (the `face` of its `STG` line: the guard test,
  `ApplyHitToEnemyGroup_020958f4`, blocks hits from within about 72 degrees of it), attacks when Sora is behind it and
  within `--reach`, else walks round its side to its back (rolling when it faces him from near). It keeps Sora's HP far
  better than the random patterns but stalls when the enemy turns often; Bizarre Room's Large Body was won by a flank.py
  opening and a fightsearch.py finish.

## Cheats: `KHR_CHEAT` (debugging)

`KHR_CHEAT=god`, `strong`, `clock`, `sp` or several with commas (off unless set; `port/runtime/khr_cheat.c`, called from debug-hook patches at the
game's damage code) lets a script cover ground without winning every fight fairly:

- `god`: Sora loses no HP (`AddClampedHealth_020a75ec`, the real-time modes; `ResolveEntryHit_020c4d38`, the turn battles).
  Hits still land, knock him back and show in `KHR_TRACE_HITS`; healing works.
- `strong`: his hits do 50 times the damage (`ComputeAttackDamage_020ac6cc`; in turn battles the hit's final damage).
  A guarded front still blocks.

- `clock`: any hit fills the clock gauge by a level (`AddGaugePoints_02073074`): Overclock abilities, then the finish command.
- `sp`: an SP prize in a system sector is worth a thousand times as much (`ApplyRewardByTier_020a7a40`): the rewards for quests cost up to 310,000 SP.

A script made with them says so in a directive, `# env KHR_CHEAT=god,strong`. The game takes that line for a comment;
`tools/khrun.py` (and the search tools) and `tools/playtest.py` set the variables it names, also from included scripts.
With the variable unset the chain's saves are the same byte for byte as before the switches.

## Live sessions: `KHR_LIVE`, `tools/floorbot.py` (debugging)

`tools/storybot.py` plays a short plan over a live session (doors, triggers, talks, questions, system sectors, fights) and writes it as an
ordinary script: `traverse24.txt` to `traverse30.txt` were made with it. `tools/storyhelp.py` and `tools/storyside.py` hold more moves for plans (the second: Olympus's layers, hidden
backdoors, a sector's rewards, talks with a question, shooter stages, Score Attacks, the Avatar Sector). A run takes at most 1,024 warps.

`KHR_LIVE=1`: the game prints `LIVE <frame>` on stderr and waits for a line on stdin whenever the last one has run out:
`hold N KEYS` (`-` for none), `state [mesh]` (the lines of `KHR_TRACE_ACTORS`, now), `probe X0 X1 Z0 Z1 Y STEP` (floor heights),
`dump`, `warp X Y Z`, `teleport WARP` (as `KHR_TELEPORT` writes it; a script with that line plays the same), `bits B/W` (session bits), `quit` (`port/runtime/khr_live.c`). One process looks and decides thousands of times, where the search tools
start a run per leg; the holds written as a script then play the same without it (not after a warp).
`KHR_TRACE_ACTORS` has two more lines for it: `TGT <id> <x> <y> <z> hp <hp>/<max> boss .. locked .. hidden ..` (live battle
targets, drawn or not; a locked one is a shot) and `SEC enemies <done>/<total> floor .. room .. terminal .. rooms ..` (a system
sector's floor; a nonzero room holds bug baddies).

A live session's `state` also has `LNK <x> <y> <z>` (every actor in the world: a labyrinth has more than the 96 `ACT` lines) and, in a running field `DCK <chosen place> <command>:<reloaded>/<reload time>:<items>:<flags> ...` (the command deck), in a turn battle,
`TBT state <s> entry <whose turn> prompt <0 none, 1 A, 2 Y>` with `TBE <i> flags <f> hp <hp>/<max>` for each fighter.

`tools/fairbot.py` plays on without cheats or warps: a stretch is built up call by call, each plan tried with several seeds and the best kept, then written
as a script (`--export`); usage in the file.

`tools/mashbot.py` presses random buttons over many saves in live sessions and reports crashes, hangs and blank screens; each run
is kept as an input script (`OUT/NAME_SEED/run.txt`). `--hotkeys` adds the player's own shortcuts by `KHR_HOST_INPUT`: the right stick
with and without Select, R held, the settings menu mashed. Usage in the file; do not rebuild while it runs.
With `--looks` each seed also has its own field view, HUD and text sizes, minimap place and look of the menus, and every frame is drawn (about eight times slower).

`tools/floorbot.py` clears system sector floors that way (run it in the container; usage in the file): rooms with bug baddies
first, over levels, gaps and bounce blox, then the terminal. It is no player: it needs `KHR_CHEAT=god,strong`, cannot push blox or
climb ladders, and finds a way on perhaps one floor in five; `--warp` puts Sora where it finds none. Made-up floors
(`tools/savedit.py --avatar-names`) let you look for one it can walk.

## Starting from an edited save: `# savedit`

A script's line `# savedit ARGS` makes `tools/playtest.py` start it from a copy of its chain save changed by
`tools/savedit.py edit` with those arguments. `KHR_SET_<KEY>=<value>` in an `# env` line sets a port setting,
`KHR_RTC=2011-01-11T12:00:00` the clock (`docs/port/avatar_sector.md`).

Tag Mode over the network (`tools/tagtest.py`, scripts `tag1.txt`, `tag2.txt` and `tag3.txt`, not in the play-test chain): `KHR_SET_TAG_WIFI=1` with `KHR_FAST=0`, as two copies must
keep the same time; `KHR_TAG_LOSS=N` loses N packets in a hundred on the way in, `KHR_TAG_PORT=N` takes another UDP port.
With a server (`tools/tagservertest.py --rom`, the same scripts): `KHR_SET_TAG_ONLINE=1`, `KHR_SET_TAG_SERVER`, `KHR_SET_TAG_PASSWORD` and, for two copies, a `KHR_SET_TAG_KEY` each (32 hexadecimal digits);
`KHR_TAG_LOSS` counts both ways there. `KHR_HOST_TEXT=<text>` is what a headless run types where the settings menu asks for a text.

## Going to a room: `KHR_GOTO`, `KHR_SETBITS` (debugging)

`port/runtime/khr_goto.c`; steps are joined by `+` and each waits for a running field:

- `KHR_GOTO=<frame>:<area>,<entry>[,<mode>[,<step>[,<event>]]]` leaves for another area as the script command "request
  area change" does. An area is the number of a room-script file `mi/mi/<area>`: 100 Destiny Islands, 200 Traverse Town,
  300 Wonderland, 400 Olympus Coliseum, 500 Agrabah, 600 Hollow Bastion, 700 Riku's data, 800 Castle Oblivion, 899 the
  ending, 900 the system sectors; `<n>01` are the later visits (mode 2 by itself).
- `KHR_GOTO=<frame>:0,<room>[,<door>[,<step>[,<event>]]]` then asks for a room of that area as a door does, again every 60
  frames until it is there (an opening event may come first), and takes a checkpoint, so "Retry" works. The step is the
  area's story (session bits 0x3300, 8 wide), which most room scripts look at. A hub room (40, in Olympus 98) shows the
  event numbered by 0x361d and goes on from it as the story does. -1 leaves a value alone.
  A later step may ask for a room from a lit field too (`2200:500,0+7000:0,40,1,1,2`). Sora stands where the room's script puts him
  (command 02:10), else at the door's marker. The room left behind may have an opening event due (session bit 0x3309); the
  switch clears it, since a player never takes a door then: left set, a room without an event stayed dark and Sora held.
- `KHR_SETBITS=<frame>:<bit>[/<width>]=<value>` writes session bits.
- `KHR_HIT=<first>-<last>/<period>`: every battle target takes a quarter of its HP as damage each period, through the game's
  own damage code (`khr_hit_targets`, once a field frame from a debug-hook patch in `RunFieldPhases_02061af4`). For fights the
  button mash cannot win: in Hollow Bastion Sora has no Keyblade. Prints `HITALL <frame> target ...`.

`python3 tools/roomscript.py 500:9` lists a room script's commands with the bits each step needs. **A room must be entered at the
step the story gives it.** Its script starts an opening event only for that step; at another one the screen may stay dark or
the trigger that ends a fight be missing (`docs/port/coverage.md` "Fights", "Blank screens").

`KHR_GOTO=2200:500,0+2400:0,40,1,-1,4` is Agrabah's event 4 and the fight after it. Steps and events the story does not
have together give states the game never makes: a script without a matching case runs off its end (`ScriptVm_RunFrame`
for ever), an event attaches an actor that is not there (a read near address 0, which the DS answers). See
`docs/port/coverage.md` before calling such a stop a bug.

`KHR_RESET_INPUT=<script>`: the input after the game resets the console ("Title Screen" in the save menu,
`port/runtime/khr_reset.c`); the program starts again and its frames count from 0. Without it a headless run ends there.

## Field objects: `KHR_TRACE_FOBJ` (debugging)

`KHR_TRACE_FOBJ=<frame>` (with `KHR_TRACE_PLAYER` and `KHR_TRACE_ACTORS`) prints, from that frame on at every traced frame, the
field units' objects (blox: ov001's entry pools, ov016's `FieldObject`) as

    FOB <pool> <index> actor <id> mode <m> phase <p> state <s> flags <f> <x> <y> <z> pair <slot> <alongZ> <leader> links <below> <above>

`actor` is the actor slot (`ACT` line); `mode` the kind (2 grey/metal blox, 5 floor tiles, 7 bounce, 9 slider, 12/13 a blue/green
pair blox); `state` 1-3 a pair sliding together and merging, 5 breaking, 6 gone; `pair` the partner's index once paired. That is how
the stair lane sector's pair blox were checked (boot log, traverse9). Start it after the field you care about has loaded: the pool
table's unused slots hold stale words in other scenes.

## Doors: the `MSH` and `FCE` lines of `KHR_TRACE_ACTORS`

A room's exits are not script triggers: they are faces of the stage collision mesh. Each face links (+0x80) to up
to four of the mesh's named entries (`GetWorldMeshNamedEntry_0203625c`); an entry whose kind list holds 1 makes
the face a door, and pushing against it for a moment (`UpdateTriggerWallContact_0206ce78`) starts the room change
(ov028's `func_ov028_020bab00`). Door entries are named `gateNN` and opened or closed by `SyncDoorMeshState_020671e0`
(kind 1 or 0); an open one points (+0x10) at a record: 0, the door taken in the next room, this door, the next room.
`KHR_TRACE_ACTORS` prints, whenever the entries change,

    MSH <index> name <12 bytes> kinds <4 bytes> [door <record>]
    FCE <entry ids> centre <x> <y> <z> normal <x> <z>

the second for every face that links to an entry (the first id is the door check; the others push back). That is
how the Alleyway's one door was found (`gate06`, a face at (-4.0, 2.0, 19.7) facing -x, to the Second District).

## Event triggers: `KHR_TRACE_TRIGGERS` (debugging)

`KHR_TRACE_TRIGGERS=1` prints the field session's event triggers whenever one changes:
`TRG <frame> <id> cfg <c> fired <0|1> on <done bit> set <1> <event name>`. The field script makes them
(command 02:06 a range trigger: room, place, shape (2 radius, 3 box, 4 box on the ground), extent; 02:08
a flag watch; 02:47 a slot) and binds an event script to each with 02:0a; `on 1` means the event has
run (session bit id * 2 + 0x331f), so a story trigger still `on 0` is where the story goes next. With
`KHR_TRACE_SCRIPT` the 02:06 operands give its place and size: that is how the shack's deck (event `e9`)
and Tidus's islet (`e5`) were found.

## Data-unit pointers: `python3 -m tools.gen datarelocs`

After a build, `tools/container.sh run python3 -m tools.gen datarelocs --objects
build/linux/link/game_objects.txt` checks every pointer in a data unit's object (an ELF relocation)
against the DS relocation table: one with no DS relocation is a number made an address (a word the decomp
names as a symbol, or one the redirect turned into a host address), which makes runs depend on the
link's layout (boot log stops 89, 93). Today only the BG control register table `data_020530d4` shows
(fixed I/O addresses, which the DS never relocates).

## Comparing builds: `KHR_DUMP_ARENA` (debugging)

`KHR_DUMP_ARENA=1` writes, beside each dumped frame, `arena_<N>.bin`: the main arena's host address
and contents (game data: keep under `build/`). Two builds with different layouts (for example one
configured with `-DCMAKE_C_FLAGS=-falign-functions=32` in another build directory) should give the
same game state frame for frame; comparing their arenas word by word, with pointers into the arena
taken off its base and other host pointers set aside, finds the first frame and word where they part
(boot log stop 89). A run's picture must not depend on the layout.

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
- `KHR_DUMP_GX=K`: beside each dumped frame, `gx_<N>.bin`: the commands of the 3D list shown and the K-1 before it, for
  drawing the frame on an emulated DS; `KHR_TRACE_SYNC=<file>`: a state line per frame for playing beside one
  (`docs/port/oracle.md`).
- `KHR_DUMP_POLYS=1`: beside each dumped frame, `polys_<N>.txt`, the 3D list shown (attributes,
  texture and palette words, screen vertices with z, w, colour and texel coordinates).
- `KHR_DUMP_STATE=1`: beside each dumped frame, `state_<N>.bin`: the I/O registers (0x4000 bytes),
  palettes (0x800), OAM (0x800) and `khr_hw_vram`, in that order (game data: keep under `build/`).
