# Boot log

How far the native build gets, newest first. Build and run as in
`docs/port/link.md`.

## 2026-12-23: Olympus's Layers 16 to 30, the last Score Attacks, every quest, the 13-floor sector (branch side4, decomp us-port-fixes 153233a04)

Run: `olympus5.txt` (from the save of `olympus4.txt`) to `olympus9.txt`, `score5.txt`, `quest3.txt` to `quest16.txt`, one after the other; `avatar7.txt` to `avatar10.txt`. No
`KHR_GOTO`, no `KHR_SETBITS`; cheats and warps inside rooms. `quest3.txt` starts from an edited save (four Scan chips linked in the Stat Matrix), and SP prizes are worth a
thousand there (`KHR_CHEAT=sp`), as the rewards cost up to 310,000 SP.

- `olympus5` to `olympus9`: after the 15 layers Phil offers 30. All of them, with Cloud, Cerberus, Hades, the Rock Titan, the Behemoth (Layer 25) and the Ice Titan (Layer 30),
  "Obtained Leather Gloves", the film and Castle Oblivion (0xbf8 is 3 then). A layer's way out lies under one of up to ten blox, drawn at random as the room is made (room script command
  07:06; 0x3791 holds the blox's number); it breaks when the room's bug level is under the mark;
- `score5`: Castle Oblivion's Score Attack (Roxas, 29,766), Hollow Bastion Part II's A (the escape against the clock and the Dragon, 72,246, the star rank, a Blizzaga) and B (the Data
  Tunnel and Sora's Heartless, 58,662). With `score1` to `score4` every world's Score Attack has now run;
- `quest3` to `quest15`: all 15 quests of the five worlds that have any, each to its reward, but for Wonderland's first (`quest1`). Their items come from system sectors behind hidden
  backdoors (sectors 2, 3, 8, 9, 13, 14, 18, 19: Scan 2 to 4), from Riku's data in Hollow Bastion Part II, which only Replay Episode opens again (sectors 22 to 25), and from
  Olympus's Layers 15 and 30. Also Tidus's friendly fight, floor challenges of some twenty kinds met and failed, wagers;
- `quest16`: Hollow Bastion Part I's hidden backdoor: sector 21's 13 floors, 99 enemies on the 11th, "???" on the last, the Ultima Weapon for 1,500,000 SP;
- `avatar7` to `avatar10`: the two floors the earlier bot had left (25 and 59), the challenges that look at the clock, a virus, a reward bought, a 91st letter, a floor removed
  (`docs/port/avatar_sector.md` "What was checked").

**Random buttons.** `tools/mashbot.py` over `traverse43` to `traverse50` with new seeds, then these and seven of the new saves: 406 runs, 13.9 million frames, about 16 minutes. None crashed
or hung. Those that ended where Sora does not walk were in a save menu, a turn battle, a sector's rewards, a film or the credits (seen in pictures, but for eight of the first runs). Two went astray through the bot's
own warps: one put Sora over the pit of Castle Oblivion's room 7 in the frame its opening event began, and the event waits for him to stand (a black screen); one put him 0.4 behind the west
wall of its Agrabah room, where he walked on outside until the time was up, and that event waits too. On foot he gets to neither place.

**No port bug found.** Nothing stopped, hung or stayed blank, and every script leaves the same save when it is played again.

**The ROM's own, seen on the way.** An item bought in the Avatar Sector's rewards costs twice as much the next time (an Elixir: 10,000 SP, then 20,000). After a fall out of a room without a pit's event Sora falls for ever (only a warp
gets him there: the Central Corruption, `KHR_TELEPORT`'s `fight` behind Sora's Heartless). A world's hidden
backdoors are announced on Select a World once a Scan chip more is linked ("Your sensor level has increased").

**Checks.** A full run: 1,579 shots, the 1,171 older ones unchanged (then two more shots in `avatar9` and one moved in `quest16`, comments only: 1,581); 171 tool tests. The new scripts under AddressSanitizer and UBSan: the same saves, and two reads not seen
before that are the ROM's own (`tools/sansweep.supp`): Olympus's bug level bar is freed in the frame that queued its picture (`UpdateGaugeFrame_020bc0ec`, 0x020bc0c4; `olympus3` has it too),
and each layer's record in the ROM's `rpg.z` says a size that runs on into the next one, past the file's end for the last three (`LoadMovieClipHeader_020baa28` only copies them). On
armhf (each new script from x86's save): 24 of 24 saves the same, 407 of 408 shots the same, the last one 5 dots apart; in `olympus5`, `olympus8` and `olympus9` the camera parts in the
traced state, as in `olympus3`. The pattern and zero builds were not run.

**Compared with the emulated DS** (`tools/oracle.py follow`, up to these places): at the portal of the second door of Riku's data (Traverse Town's First District) the camera stands inside a
grey blox, and the upper screen shows only its side behind "Enter the system sector?" (`quest6.txt`, 7,258): the DS shows the same. The black upper screen behind Phil's question about the
layers, open since `olympus3`, is the DS's too.

**Not reached:** these places without cheats and warps; the Scan chips put in by hand in the matrix; every row of the rewards.

## 2026-12-23: Agrabah played fairly as far as the genie, Hollow Bastion begun on foot (branch fair-agrabah, decomp us-abi2 6ef5a07b5)

Run: `fair15.txt` (from the save of `fair13.txt`) to `fair20.txt`, one after the other; `fair21.txt` from the save of `traverse28.txt`. No `KHR_CHEAT`, `KHR_TELEPORT`, `KHR_GOTO`,
`KHR_SETBITS` or `KHR_HIT` in them, but `traverse28.txt`, whose save the last one starts from, was made with cheats and warps.

- `fair15`: the merchant in the Plaza (eight Hi-Potions, Cure), the deck, a save; `fair16`: the lamp, time stops, Iago caught three times (the Plaza; the Palace Gates, where the pink blox
  under his column is struck and he flies off; the Bazaar, over the roof with its two moving blox), the Cave of Wonders' entrance, a save;
- `fair17`: the Stat Matrix's two processors linked (LV 9 to 15), the Keyblade Olympia, the entrance's system sector, five rewards, the Hall of Beginnings on foot, a save at LV 16;
- `fair18`: back to the second strange portal, its three floors (ladders, bounce blox, floors drawn at random), Block, a Debug Device, the Hall once more, a save at LV 18;
- `fair19`: the Gauntlet's islands and fans, ten Hi-Potions from the Moogle, a save; `fair20`: the blocks, the lift's three waves, Jafar (196 HP, the solid one of three), the Keyhole behind
  the blox with 2:50 left, the genie's first stage, and the start of his second. No save;
- `fair21`: Hollow Bastion: eight Level Up chips (LV 2 to 14), Hi-Potions, the locked castle doors, on foot to the lift, the Waterway's first pair of switches. No save.

**No port bug found.** Nothing stopped or crashed, and Sora did not fall through a floor. What looked like one and is not: the hunt's clock ran out four times too soon. Twice of that is
the scripts' own clock (`KHR_FAST=1` runs twice as fast as the DS against the frames, `docs/port/input_scripts.md`), so these scripts run with `KHR_FAST=2`; the other two is the game's: while
Jafar's shadow touches Sora the time goes twice as fast (`FieldObject_HandlePush_0208334c` sets the timer's rate to 0x2000).

**How hard it was.** The entrance's sector was lost in every one of 5 tries at LV 9 and in 7 of 15 at LV 15 with Olympia; the second sector's last floor was won in 6 of 20, the Hall's second crossing in
1 of 10, the lift in 9 of 20 or fewer, Jafar in 4 of 20, the genie's first stage in 2 of 15. Each script holds the try that was won. Jafar's pattern (which of the three is solid, where he goes when struck) was
watched in a run with `KHR_CHEAT=god` that is not part of any script.

**Not played fairly:** the genie's second stage (Iago, 190 HP, sits on floating blocks 6 up; the bot reaches him for two blows of 4 or 5 at a time and is burnt meanwhile: 0 of 50 tries) and
all that follows it to the world's end; Hollow Bastion from the Waterway's second pair of switches (the way there leads between hurting blox) on, with Goofy, Donald, the emblem pieces, Pete and Riku.
Those stay with `traverse28.txt` and `traverse29.txt` on (cheats, warps).

**Checks.** 1,221 play-test shots, the 1,171 older ones unchanged; on armhf the seven new scripts (and the 42 whose saves they need) leave the same saves and shots, the new ones also the
same state on every frame.

## 2026-12-23: Olympus Coliseum played fairly, Agrabah as far as Iago (branch fair-olympus, decomp us-abi2 6ef5a07b5)

Run: `fair7.txt` (from the save of `fair6.txt`) to `fair14.txt`, one after the other; no `KHR_CHEAT`, `KHR_TELEPORT`, `KHR_GOTO`, `KHR_SETBITS` or `KHR_HIT`.

- `fair7` to `fair10`: Layers 01 to 04, a save after each: Hercules, Cloud (520 HP) beaten, his question answered with the upper line, the battle beside him;
- `fair11`: six Hi-Potions from the Moogle; Cerberus (1,248 HP) and Hades (1,040) one after the other with no rest; the world's end, the movie, Agrabah's Plaza, a save;
- `fair12`: Main Street's bandits, Aladdin at the Palace Gates, "Find Jasmine!", a save; `fair13`: LV 9, Jafar in the Alley, "Find Aladdin!", a save;
- `fair14`: the lamp, time stops, Iago found twice in the Plaza and caught once, on to the Palace Gates, where the time runs out and the hunt starts again. No save.

**The metal blocks that shut the way: the black and red blox beside them are the bugs.** Breaking those (and winning battles) lowers the room's bug level, and under the
bar's mark the metal blox turn into ones that break. The bot had only fought. It was no port bug.

**How the turn battles are won.** A strike goes on when A is pressed while its prompt shows, and Y at its prompt halves a hit; a press up to four frames before the prompt
spoils it (`HandleTimedPressWindow_020c433c`), so tapping fails. Items and licenses cost no turn. `tools/fairbot.py` sees the prompt through a new `TBT` line of a live
session (a debug hook in `UpdateTimedPressPanel_020c4474`) and presses then: a quicker eye than a player's, but only buttons.

**How hard it was** (Beginner, LV 7 to 9): Cerberus and Hades were lost some thirty times while the potions and licenses were worked out, then won with 3 of 8 seeds; the first
bandits beat Sora in 4 of 12 tries, Jafar in the Alley in 11 of 12 with the last way of fighting (won with 5 HP of 80). Each script holds the try that was won.

**No port bug found.** Nothing stopped or crashed, and Sora did not fall through or stick in anything. Cloud's question and the door of Layer 04 come again as long as the lower
answer, where the cursor starts, is taken: that is the ROM's script. That LEFT and RIGHT change sides in
the Keyhole's stage 3 while the view is turned over is the DS's too: `traverse16.txt` followed on the ROM (`tools/oracle.py`) moves Sora the same ways under the same keys, the
swap (script frames 45,000 to 48,000) and the way back included.

**Checks.** 1,171 play-test shots, the 1,111 older ones unchanged; on armhf the 26 scripts up to `fair14.txt` leave the same saves and shots (in `fair7` to `fair10` the camera
parts in the traced state, as in `traverse18` to `traverse21`).

**Not played fairly:** the rest of the hunt for Iago (at the Palace Gates he hides out of the bot's reach), the Cave of Wonders, the Gauntlet, Jafar's end, Hollow Bastion.

## 2026-12-23: Wonderland played fairly to its end (branch fair, decomp us-abi2 6ef5a07b5)

Run: `fair1.txt` (from the save of `traverse10.txt`) to `fair6.txt`, one after the other. No `KHR_CHEAT`, `KHR_TELEPORT`, `KHR_GOTO`, `KHR_SETBITS` or
`KHR_HIT`: every step, jump, fight and menu is by buttons, made with the new `tools/fairbot.py` (it reads positions, HP and the guards; it writes nothing).

- `fair1`: Stat Matrix (three Level Up chips lying unused since Traverse Town: LV 2 to 5; the difficulty dial on Beginner), Command Matrix (Blizzard,
  Thunder, a test conversion), the chair and table, System Sector A on foot with its ladder and bug Large Body, the Doorknob, a save;
- `fair2`: the Hedge Maze's backdoor, blast blox, the Core Blox on its tower, past the six Card Soldiers, a save in the Lotus Forest;
- `fair3`: the forest's two Inklings, the Aimless Path and its north-west Inkling (seen there once and sent back), a save in the garden;
- `fair4`: the fight at the table, two Inklings, the Card Soldiers that run, System Sector C's three floors, the Watch for the White Rabbit, a save;
- `fair5`: the Moogle's shop (Thundara), two commands converted, the Rose Garden's portal maze, the White Roses for the Card Soldier, the Bizarre
  Room's ladder to the Cheshire Cat's Inkling (13/16), a save at LV 7;
- `fair6`: Alice's four questions, the Crank Tower from both sides, round the hedges to the birdcage, the Keyhole's three shooter stages with the
  Trickmaster three times (630 HP each; quick taps under him do twice the damage of a held lock; HP 56 of 74 at the lowest where kept), the world's end, Olympus
  Coliseum and a save in its Vestibule at LV 7 (one more Level Up chip owned).

**No port bug found**; nothing stopped, and Sora never fell through the floor or stuck in the scenery. Looked wrong and is not a fault, or is not settled:
the Card Soldiers of the Aimless Path run at about 0.7 a frame while its glitch lasts (seven times Sora's walk; the KH Wiki's walkthrough says the same of
the original); the lower screen goes black for some frames as an event's end fades it; in stage 3 of the Keyhole LEFT and RIGHT change sides when the view turns
over. None of these was compared with the emulated DS.

**Still not played fairly:** Olympus from Layer 01 on, Agrabah, Hollow Bastion. In Layer 01 the first two turn battles are won by A alone, then the west
room's metal blocks stay shut because the bug level is over the bar's mark; how a player lowers it has not been worked out.

## 2026-12-22: Olympus's Layers 01 to 15, Phil's quest, two Score Attacks, the Gauntlet on foot (branch side3, decomp us-abi2 6ef5a07b5)

Run: `olympus3.txt` (from the save of `sector1.txt`), `olympus4.txt`, `quest2.txt`, one after the other; `score3.txt` (from `sector1.txt`), `score4.txt`;
`gauntlet1.txt`, `gauntlet2.txt` (from `traverse27.txt`). No `KHR_GOTO`, no `KHR_SETBITS`. Warps and cheats inside rooms, but none in the Gauntlet.

**Why the way into the layers was shut: it is not there, in the ROM's own script.** In a Questploration the Vestibule (room 400:76) has one door, to the
gates outside (room 71); the dark opening behind Phil holds a hidden backdoor (Scan 3), no passage. The layers open from Phil's talk (event `phil`: story
step 2, scene 98, room 1), which only Replay Episode starts. After the first visit he asks "How many layers are you ready to take on?": 5 or 15
(session bits 0x388a, 2 wide). How often the world was finished is in 0xbf8, 2 wide: 1 after Hades, 2 after the Rock Titan, 3 after Layer 30; 30 layers
are offered after the 15. Not a port bug, and nothing there read an unset value.

- `olympus3`: 15 layers asked for; Layers 01 to 05 with Cloud's question, Cerberus and Hades, a save in the Save Room;
- `olympus4`: Layers 06 to 15, Hades, the Rock Titan, Phil, the replayed episode's end, Select a World, a save in Castle Oblivion. A room's metal blocks
  turn into ones that break once its enemies are beaten and its bug level is under the bar's mark; one of them hides the way out (0x3791, 10 wide, names it);
- `quest2`: Phil's first quest, done with the Rock Titan's wristbands: "Obtained Debug Device: R.", as the walkthroughs say;
- `score3`, `score4`: Traverse Town's Score Attack (21,870 as its last stage is counted) and Wonderland's (26,300, a new record), to Select a World;
- `gauntlet1`: the Gauntlet from its save point to the barred door on foot: two moving platforms, the enemies, the hammers; `gauntlet2`: a missed platform, the pit,
  the room below, its steps, "Find the backdoor!". While the way was sought Sora fell from four places, each time into the room below; none crashed.

**Doors and triggers against unset values.** Every room of the ROM (181, one start each with `KHR_GOTO`, 5,000 frames of mixed buttons) ran in the ordinary build
and in the two builds that fill uninitialised locals with a pattern and with zero: Sora's path and every trigger's state are the same in all three, in all 181.
This finds only doors that the buttons touched, at one step of each room's story; the code's door conditions were not listed one by one. 154 rooms end well, the
other 27 the same way in each build: 20 where Sora stays held, 6 scene rooms (40, 98) started without a scene, which loop, and a crash in 500:21 (`ScriptCmd_AttachActorObject_0208e524`
copies from a bad address), a state only the jump makes (`docs/port/coverage.md`). The Plaza entered from the menu is right.

**Checks.** 1,065 play-test shots, the 1,027 older ones unchanged; sanitizer, pattern and zero builds over the new scripts: no new report, the same shots and saves; armhf:
the same saves and shots. In `score4`, `olympus3` and `olympus4` the camera's position parts on armhf in its traced state, as in `traverse18` to `traverse21`.

**Seen.** The upper screen is black behind Phil's question about the layers, and the lower screen is white for some frames as a turn battle begins; neither was
compared with the DS.

**Not reached:** Layers 16 to 30 with the Ice Titan; quests of Traverse Town, Destiny Islands and Agrabah (their items are rewards of backdoors that ask for Scan 2 to 4
and 7,000 to 310,000 SP; Hollow Bastion Part I has none in the walkthroughs read); falls in other rooms with pits.

## 2026-12-22: random buttons, the deck, a floor challenge won, two Score Attacks (branch side2, decomp us-abi2 6ef5a07b5)

Run: `tools/mashbot.py` over every save, and `deck1.txt`, `sector1.txt` (from the save of `quest1.txt`), `score2.txt` (from `sector1.txt`), `pit1.txt` (from
`traverse27.txt`). No `KHR_GOTO`, no `KHR_SETBITS`; cheats and warps inside rooms.

- `mashbot`: 88 saves with eight seeds each: 688 runs of about 32,000 frames, 23.3 million in all, some 19,800 openings of the menu, 49,000 talks or event waits
  and 19,900 rounds of fighting. Two runs crashed (one cause, below), none hung or stayed blank; 48 ended in a shop, a save menu, a turn battle, an event or, through a
  warp, inside a wall (seen in pictures) Menus, the map, the deck and START are pressed in the air, in fights, at doors, in talks and as rooms load; START and its Skip in talks;
- `deck1`: the deck emptied and used empty, seven spells, five items and an attack used, the clock at its highest level, START in a finish command, another Keyblade;
- `sector1`: a floor challenge won (35 blox: 100 SP come back as 200), one lost, the deck, Keyblade and finish command changed between a floor's last
  enemy and its terminal, an accessory bought for 1,200 SP and put on, the sector left after its first floor, a save. With enemies near, START only pauses;
- `score2`: Agrabah's and Hollow Bastion Part I's Score Attacks with their scores, and "Return to Main Story".

**Fixed: a crash in Agrabah's Gauntlet** (`GetMenuItemWorldMarker_02067fa4`, a named patch). Sora falls into the pit; its event leads to the room below, but
in the 32 frames of its fade he touches the door to the Hall of Beginnings, and the door's number stays behind: the room below has no marker "pent20". The ROM
reads address 8 then (code words: a place 108,000 units away) and the emulated DS did not arrive where the port now does; natively it was a segmentation fault. Now
Sora keeps the place that the room's script gave him. The random runs met it by a warp under the floor; eight falls beside the door did not touch it.

**Fixed for headless runs only:** a movie skipped after its sound had ended waited for ever on the fast clock (`khr_irq_async`; the real clock was right).

**The sanitizer's lower-screen upload is the ROM's.** A floor challenge's board is built twice in one frame (`CreateBoardScreen_020b6800`, then
`ResetBoardCursor_020b72e4`): the second build frees the six pictures that the first one queued for the VBlank, loads and queues them again. The first uploads
read freed blocks, the second ones are right. Listed in `tools/sansweep.supp`.

**Not faults.** "Destroy 35 blox" counts hits, not blox: those that a blast takes with it do not count (`FieldObject_TakeDamage_020a229c`). A warp asked for
inside a turn battle waits for the field and leaves it white: the bot no longer does it.

**Not reached:** Olympus's optional layers (as a Questploration the Vestibule's way in did not open; Phil's quest is taken), Replay Episode to its end, Score
Attacks of Traverse Town and Wonderland (begun: side-scrolling and shooter stages), Hollow Bastion Part II and Castle Oblivion, quests of other worlds.

## 2026-12-22: what lies between the scenes: matrices, shop, a quest, Score Attack, a game over (branch side, decomp us-abi2 6ef5a07b5)

Run: `matrix1.txt` (from the save of `traverse50.txt`), `shop1.txt`, `quest1.txt`, then `score1.txt` and `gameover1.txt` (both from the save of
`quest1.txt`), made with `tools/storybot.py`. No `KHR_GOTO`, no `KHR_SETBITS`; warps in all five, `god,strong` in all but `gameover1`.

- `matrix1`: two commands converted into one (with the "Command LV +2" bonus), two spells test-converted, a Keyblade and its clock abilities, Level Up
  chips, the difficulty cheat (Critical), the loot cheat (x3.0 at 88 % HP: 72 becomes 63), the config, the tutorials;
- `shop1`: the Moogle's shop (a chip bought for 400, one sold for 300), Cid's quest, a talk skipped with START, the Quest List;
- `quest1`: Wonderland's Questploration: Alice's teacup, bought for 700 SP in a system sector with floor challenges (100 SP wagered on the first floor, the second floor's wager lost), her Debug
  Device, the quest's crown in the list;
- `score1`: the Darkside's Score Attack (the score, a new record, three bonus items), then Replay Episode to the Station of Awakening;
- `gameover1`: Sora falls to a system sector's enemy: the main menu from there, Continue, Load a Game.

**Fixed: skipping a talk in a field with START crashed** (a write to 0x04000050). `ScriptVm_FinishSkip_0202599c` gives a register's address to a call
as `REG_DISPCNT_ADDR + 0x50`, a form the redirect did not know; it is the only place that has it. The story's talk scenes skip on another branch.

**Not faults.** Olympus Coliseum has no Score Attack: the ROM's menu gives world 3 two choices where the others have three
(`RefreshChoiceMenu_020c4d6c`). Cid's wrench is a reward of system sector 8, whose backdoor shows only with two Scan chips (session bits 0x1a0f, 3 wide,
from `BuildAbilityTable_02050ea4`); Selphie's life preserver is the same (sector 2). Alice's teacup (sector 12) needs none.

**Open:** under AddressSanitizer a floor challenge's start uploads a lower-screen BG3 picture (`func_02013ee4`, queued for the VBlank) that reads over a
heap block's header: the buffer is freed first or the size is too long. It stays inside the arena, the picture is right; not looked into further.

**Not reached:** Olympus's optional lower layers, a floor challenge won, Cheat Tuners other than these two, other worlds' Score Attacks, fusing at
every level, selling at other shops. **Played fairly:** New Game to the Doorknob's save in Wonderland (`awakening.txt`, `islands.txt`, `traverse.txt` to
`traverse10.txt` have no `# env` line: no cheats and no warps); everything after it has them.

## 2026-12-22: Castle Oblivion's rooms, Roxas, the ending and the clear save, without jumps (branch story4, decomp us-abi2 6ef5a07b5)

Run: `traverse43.txt` to `traverse50.txt`, each from the save of the one before, made with `tools/storybot.py`. No `KHR_GOTO`, no `KHR_SETBITS`,
no `KHR_HIT`; `KHR_CHEAT=god,strong` and warps inside rooms: not a fair play-through. **No new stops; one fault that the
sanitizer found is patched.**

- `traverse43`: Traverse Town: the Heartless round Huey, the three brothers sent back to Cid ("Yes" each time: "No" leaves the room as it was),
  Louie behind his blox, the last Heartless, Cid (step 6), a save;
- `traverse44`: Wonderland: Alice, the Rabbit, two Card Soldiers, the watch, the Cat behind his blox; four answers end the room (step 8), a save;
- `traverse45`: the Coliseum: Hercules's round (ends on time), Cloud's, Hades's (step 10), a save;
- `traverse46`: Agrabah: Iago flies out of one of 26 boxes and is caught (step 12), a save;
- `traverse47`: Hollow Bastion: three doors with two switches each, Pete, the glass bridges, Maleficent (step 14), a save;
- `traverse48`: Roxas (steps 15 and 16), a save; `traverse49`: the last card, the King and Namine, the ending movie, the credits and the last
  movie at full length, the battle report, the clear save (with its crown), the title screen;
- `traverse50`: the clear save loaded (the Entrance Hall), Select a World with every world open, a Questploration of Traverse Town, a save there.

**Skipped by warps:** the walks and climbs in the rooms, Agrabah's way from box to box, and all of Hollow Bastion's bridges but the first.

**The fault:** `ScriptOp_ApplyStageEventOutsideModeSeven_020b2550` (command 77 of the battle scripts, here as Pete falls) resolves four operands where the
command has two, as the ROM does, and drops the values. What follows the command can look like a reference, which makes a pointer out of any number; the
port could crash there. The dead reads are left out.

## 2026-12-22: Hollow Bastion from the emblem pieces to Castle Oblivion, without jumps (branch story3, decomp us-abi2 6ef5a07b5)

Run: `traverse31.txt` to `traverse42.txt`, each from the save of the one before, made with `tools/storybot.py`. No `KHR_GOTO`, no `KHR_SETBITS`;
`KHR_CHEAT=god,strong`, warps inside rooms, and `KHR_HIT` in the Great Crest (Sora has no Keyblade): not a fair play-through.
**No new stops; two faults that the checking builds found on this way are patched.**

- `traverse31`: the last three emblem pieces (first library, upper Entrance Hall, Castle Gates), each behind its switches; step 13, a save;
- `traverse32`: the entrance hall's door, the Great Crest's waves, the High Tower ("Go after Pete!", step 15), a save;
- `traverse33`: the tower's two switches, "Find the backdoor!", its sector (two floors), the way open again, a save;
- `traverse34`: the Keyblade back, Pete twice, Riku three times, the world's end, the movie, Riku's data (world 700), a save;
- `traverse35` to `traverse38`: its doors one by one (Destiny Islands, Traverse Town, Wonderland, Agrabah), a portal and a sector each, a save each;
- `traverse39`: the Chapel's Riku, "Escape" (step 11), a save; `traverse40`: the side-scrolling escape, the Dragon, the Grand Hall, a save;
- `traverse41`: the Data Tunnel (shooter), Sora's Heartless in five rounds, the movie, Castle Oblivion's Entrance Hall (world 800), a save;
- `traverse42`: the Destiny Islands card, Selphie, the two cards on the floor and their Heartless, the room's end (step 4), a save.

**Skipped by warps:** the walks and climbs in the rooms, the sectors' levels and nearly all of the side-scrolling escape (steps of 3.5 units along
its checkpoints).

**The two faults** (patches with the ROM's evidence; both for upstream):

- `UpdateTriggerWallContact_0206ce78` (walking into a door) never sets the y of Sora's facing, nor does the ROM: with a normal that is not quite level,
  what the stack held decided whether a door opens. With pattern-filled locals the High Tower's gate (gate23) stayed shut and the story
  stopped there. Now 0.
- `ResolveContactPushOut_020382b0` (pushed out of a box) keeps up to six axes in an array of four. On the DS entries 4 and 5 fall into a spent
  temporary; GCC keeps other locals there. Now six long. Reached in the sectors of `traverse33`, `35` and `38`.

`tools/bisect_init.py` now plays a script with its `# env` lines; without them it saw no difference.

**What looked odd:** Sora is LV 1 with red numbers in Riku's data: its rooms start with a Stat Matrix at 0 % power, and the
script's own commands (02:53, 02:54) run as the hub starts (read from the screen and the script, not compared with the ROM). Without a Keyblade the piercing hit of `KHR_HIT` does 1 HP to most sector enemies; his
commands (X: Goofy Turbo) beat them. In the side-scrolling stage a warp out of the camera's view puts Sora in the bubble in which the stage
carries him back, and there warps do nothing.

## 2026-12-22: Agrabah to its end and Hollow Bastion's first half, without jumps (branch story2, decomp us-abi2 6ef5a07b5)

Run: `traverse24.txt` to `traverse30.txt`, each from the save of the one before; made with the new `tools/storybot.py`. No `KHR_GOTO`, no
`KHR_SETBITS`; `KHR_CHEAT=god,strong`, warps inside rooms, and `KHR_HIT` in the Entrance Hall's fight (Sora has no Keyblade): not a fair
play-through. **No new stops, no game patch needed.**

- `traverse24`: the Alley, Jasmine and Jafar, the fight, "Find Aladdin!" (step 5), the Plaza, a save;
- `traverse25`: the lamp, time stops, Iago found in the blox of the Plaza and the Palace Gates and caught three times, the cave's entrance (step 15), a save;
- `traverse26`: the first backdoor (one floor), the Hall of Beginnings, the Genie, a save; `traverse27`: the second (three floors), the Gauntlet, a save;
- `traverse28`: the lift's three waves, Jafar, the Keyhole found in time, Jafar as a genie, "World complete!", the movie, Disney Castle, Hollow
  Bastion's Castle Gates, a save;
- `traverse29`: the castle doors, the lift, the Waterway's switches b01 and b02, the Entrance Hall's fight, Goofy (step 10), a save;
- `traverse30`: Donald (step 12, "Collect all the emblem pieces!"), a save.

**Skipped by warps:** the walks inside the rooms, most enemies, the sectors' levels, the Gauntlet's bridges and traps, the climbs between
the switches and all the Castle Gates' own switches.

**The green rooms are right.** `tools/oracle.py follow traverse25 --puppet --god --strong`: the ROM itself, from the same save, draws the
Plaza and the Palace Gates in the same green with the same columns of digits while time stands still. It stops keeping step at ~20,800, before
the Bazaar; there `replay` (the DS's hardware drawing the port's frame) gives the same picture.

**A hang that looks like the game's own.** If Jafar's last stage is won while Sora hangs over the Terminus's pit, the end event starts with him there
(the room keeps his place), waits for him to stand (`TryFinishIntroSequence_02088384`), and `CheckFallOutOfBounds_020c7d54` puts him back
20 units up over the same spot each time he falls out: it never ends. Neither routine is patched by the port, so by the matching
decompilation the DS should do the same; that has not been tried on it. The script ends the fight elsewhere.

**The sanitizer sweep had not played what it said.** `tools/sansweep.py run` did not set the scripts' `# env` lines, so every script made with cheats or
warps played on without them, somewhere else (`traverse16` never left the Bizarre Room). It sets them now. The whole chain under the address and
undefined-behaviour sanitizers and with two contents for uninitialised locals: 821 pictures and all saves the same; the seven new sites are
reads the ROM makes too, or our own trace (`tools/sansweep.supp`). On ARM `traverse24` to `30` leave x86's saves and pictures.

Open: the emblem pieces (one of four taken: the Waterway's by the lift), the Lift Stop, then the rest of Hollow Bastion.

## 2026-12-22: Olympus Coliseum to its end and Agrabah's first steps, without jumps (branch story, decomp us-abi2 6ef5a07b5)

Run: the chain to `traverse16.txt`, then `traverse18.txt` to `traverse23.txt`, each from the save of the one before (`traverse18.txt` includes
`traverse17.txt`, which does not save). No `KHR_GOTO`, no `KHR_SETBITS`; with `KHR_CHEAT=god,strong` and warps inside rooms, so not a fair
play-through. **No new stops, no patch needed.** Doors, triggers, events, fights, layer reviews and saves go the game's own way:

- `traverse18`: Layer 01's exit (under the north room's far-west block, trigger `warp_in`), the Save Room, a save;
- `traverse19`: Layer 02: Hercules, the fight beside him, Hades, the way out, the Moogle's licenses, a save;
- `traverse20`: Layer 03: the turn battle with Cloud, a save;
- `traverse21`: Layer 04: Cloud and the Heartless, the three-man battle, the door, a save;
- `traverse22`: Layer 05: Cerberus, Hades, "World complete!", the Vestibule, the movie, Agrabah's Plaza, a save;
- `traverse23`: Main Street, the Palace Gates, "Find Jasmine!" (step 2), back through both doors to the Plaza, a save.

The Titans are not on this way: `had_end` leads to the world's end, and Layers 06 to 30 are for later visits (not played here).

**What looked like a loop is the game's:** Cloud's scene in Layer 04 asks a question whose lower answer leaves him, and the scene repeats at
the next step onto trigger `cloud`; a button mash takes that answer every time. The upper one starts the battle.

**Skipped by warps:** the walks between the rooms, Layer 02's colour walls 1 and 2, the layers' bug level walls, parts of Layer 05's bridge, the
Palace Gates' enemies.

**On ARM** (`tools/playtest.py --arm`) all 57 scripts leave x86's saves and all 781 shots are the same. At first `traverse18` and `traverse20` did not: after a
turn battle `StageStateFinish_020c07cc` (ov041) stores the HP of Hercules and Cloud (session bits 0x3703, 0x3713) even when they were not in it, and takes it
from the stack; the ROM does the same, and it does no harm (full HP is written when one joins). Patched to one value. The state trace "parts" in `traverse18` to
`traverse21`; looked at in `traverse20`, that is two frames at a room change in which the camera's fields hold host addresses. Builds with two contents for
uninitialised locals give the same pictures and saves for `traverse17` to `traverse23`; the address and undefined-behaviour sanitizers have not run over them.

Open: the Alley (Main Street's west doors, step 2), then the rest of Agrabah.

## 2026-12-22: every fight to its end (branch coverage2, decomp us-abi2 6ef5a07b5)

Run: `tools/fights.py`, `tools/areasweep.py --blank`, `tools/blankcheck.py`. No new stops in the game. The 39 boss and forced fights end and
the game goes on; the play test that stayed white after the Behemoth had come in at the wrong step of the story
(`docs/port/coverage.md` "Fights", "Blank screens").

## 2026-12-22: every room of the game, started one by one (branch coverage, decomp us-abi2 6ef5a07b5)

Run: `tools/areasweep.py` (rooms at each step of their story, every scripted event), random menu, touch and battle runs, and
nineteen new play-test scripts. What ran and what never did: `docs/port/coverage.md` (61.9 % of the functions before, 88.1 %
after; 92.0 % of the code bytes). New worlds: the rest of Olympus Coliseum (Layers 02-30 with Hercules and Cloud, the Behemoth),
Agrabah, Hollow Bastion with Donald and Goofy, Riku's data, Castle Oblivion, the ending and the later visits; new modes: the
Debug Reports, the Theater, all deck commands and finish commands, a lost turn battle. None of it is a play-through.

| Stop | What | Cause and fix |
|---|---|---|
| 112 | stubs `func_ov076_020c8b50`, `_020c8b58` in the Command Matrix | original assembly: HAL C (`port/hal/menu_state.c`) |
| 113 | stub `func_ov077_020c5c1c` (help on the Gear Matrix, found by reading the stub list) | gap fill from the EU source; with it G2D's 1D OBJ canvas (`func_02016cac`, `func_02017a58`), HAL C |
| 114 | "Title Screen" in the save menu hung for ever in `OSi_DoResetSystem` | it is the console's soft reset: the program starts again with the game's boot parameter (`runtime/khr_reset.c`; on the Vita, which has no `khr_host_restart` yet, it leaves the game) |
| 115 | jump into data at a finish command (overlay 0x42) | `data_ov021_020b500c` names ov061's bytes at 0x020d8549; ov066's constructor is meant: patch |
| 116 | no crash: ov053's code ran for the Sora beside Donald and Goofy | `data_ov051_020c73d0` names ov053's initializer for overlay 0x36, ov054: patch |
| 117 | not reached: session state 3 would jump into ov033's data | `func_ov001_02062bf4` means ov029's installer: patch |

The Debug Reports crashed too (`GetBGExtPlttSlot_0202aee4`, a register base added to an integer); the sanitize branch had fixed it.

**Ambiguous references.** The link report lists (`ambiguous`) the 344 references whose relocation names several overlays, with
what each overlay holds there and the one chosen. All were read; stops 115 to 117 are the wrong ones. The "79 guessed
references" of older notes are the port's own GL and EGL names: since `wonderland2` no game reference is resolved by a guess.

**The key on the START-GOAL bar blinks by design.** It is a sprite of the map screen (ov023, `ResetMapMenuCursor_020b69bc`) with a
running animation; no code hides it. Over 512 frames of stage 3 it is shown for 40 and gone for 44, without a break.

**Fixed: a pose change could flash black** (branch `arm-route`; `docs/port/render.md` "When a picture is drawn"). In Castle Oblivion's
event 28 Sora was a black silhouette for one VBlank (5,200) as his picture changed.

## 2026-12-21: the route under checking builds (branch sanitize, decomp us-abi2 6ef5a07b5)

No new part of the game; the chain to `traverse11.txt` run under sanitizers and with calls and uninitialised locals checked
(`docs/port/sanitize.md` has the method, the findings and what was left alone).

| # | Stop | Where | Fix |
|---|---|---|---|
| 107 | (sanitizer build) a file opened by name "fails" | `FSi_InvokeCommand` <- `func_0200cc40`, void | patch: return the result |
| 108 | (sanitizer build) a store into code | `SpawnCueHandler_020acd14` <- `DispatchCommandHandler_020ad508`, void | patch: return the cue |
| 109 | (recorded calls) the event script never ends | `ScriptVm_RunFrame_02025b18` <- `ScriptCmd_ResetAndDispatch_020bdcc8` and two more, void | patches: return the handler's result |
| 110 | fault 0x04000009 opening the record menu | `GetBGExtPlttSlot_0202aee4` (`addr += HW_REG_BASE`) | redirect rule |
| 111 | (armhf) Tidus's battle plays differently | random seed, `CloseResultsSession_020bae34`: a u64 for two words | patch: pass words |

Frames and saves of the ordinary build: the same before and after (345 shots).

## 2026-12-21: the Avatar Sector (branch avatar, decomp us-abi2 6ef5a07b5)

Run: `avatar1.txt` to `avatar6.txt` (`docs/port/input_scripts.md`); how it all works, what was checked and what was not:
`docs/port/avatar_sector.md`. Floors 1-6, 9, 10, 95 and 100 play as scripts, with `KHR_CHEAT=god,strong`; a warping bot cleared 98 of the
100. The floors themselves needed no fix: the stops were in the menus around them.

| Stop | Where | Cause and fix |
|---|---|---|
| 104 | crash opening the Avatar Menu (`UpdateMenuContext_02064328`, a NULL state function) | `gMenuStateTable` and `gMenuStateCallbackTail` have no address in their names, so the link stubbed the table with its first word only; `place_unsuffixed` in `tools/gen/link.py` puts such globals at their DS addresses |
| 105 | stub `func_ov015_02075034` opening a balloon letter | gap fill (EU `FormatResultPanelText`); with it `func_ov015_02073e1c` (EU `WH_StateInStartScan`), which Tag Mode's scan calls |
| 106 | black screen leaving Tag Mode | the wireless manager never answered: `port/runtime/khr_wm.c` |

## 2026-12-22: Wonderland's end, the shooter stages and Olympus Coliseum's turn battles (branch wonderland2, decomp us-abi2 6ef5a07b5)

Run: the chain to `traverse10.txt`, then `traverse11.txt` to `traverse17.txt`, each from the save of the one before. These seven
are made with cheats and warps (`KHR_CHEAT=god,strong`, `KHR_TELEPORT`; `docs/port/input_scripts.md`): they look for port bugs and
are not fair play-throughs. `traverse11.txt` replaces the fair version that ended at "Terminal open!" with no save.

**The saves that changed with the sound merge are right.** The bytes are two values, and both follow from one wait:
- save data 0x6b8 and 0x6bf (file 0x6f0, 0x6f7) are one field, session bits 0x35d2-0x35e2 (17 bits, most significant first): the
  seconds the world's timer has run (`SaveElapsedSeconds_020630bc`): 175 with the driver, 176 without;
- save data 0x28c7 (file 0x28ff) holds bits 30-31 of the slot's stamp, a random number of 0-3 that `ConfirmSaveSelectStep_020c5a0c`
  draws at each save (the slot's picture);
- the rest is the SHA-1 at 0x24-0x37, and the mirror of all of it 0x3c18 further on.
An event's end (`ShutdownPanelScene_020bab54`, ov036) waits until no sequence plays on sound players 2-31, 60 frames at most. The
old stub said "none" at once; the ARM7 driver says so when the effects really end. After Alice's event in the Clearing the next
script command (the room change) runs at 74,495, not 74,479. From there the random numbers are drawn at other frames, which gives
another picture number, and the world's timer ends a second lower. The DS waits the same way, so the new values are the ones to
keep: no port bug, nothing to fix. (`KHR_SOUND=0` brings the old waits back: the chain run that way differs from the driver's in
exactly these bytes, first at `traverse9.txt`'s save.) That the timer stands still during the wait was not traced; it is the
reading that fits both values.

**Stop 99: crash in the Keyhole's shooter stages.** `GaugePanel_Update_020cfd1c` read +0x934 of NULL: its second argument is the
actor, which the thunk `func_ov059_020cbe80` leaves in r1 (`ldr r1,[r0]; add r0,r1,r0; bx r3` in the ROM) and its C does not pass.
Patched (`port/patches/ov059/`).

**Stop 100: stub `func_0200dc38`** (MATH_QSort, original assembly): the shooter sorts its effects with it. HAL C
(`port/hal/math_qsort.c`, `qsort_test`), with the assembly's pivot, scans and swaps, so equal elements end in the same order.

**Stop 101: jump to 0x020bf0cd at the first turn battle.** ov041's two state tables (`Data_ov041_020cf8c0`, `_020cf958`) hold their 53
functions as bare numbers, and the relocation list has no entries for them. Patched to symbols; a scan of every data unit found no
other function address written as a number.

**Stop 102: ov041 bound to the wrong overlays.** With no relocation inside the unit the link took the lowest-numbered overlay that
covers the address: five ov041 units read ov030's word for the battle's context, and `func_ov035_020ba7dc` called the middle of an
ov040 function for ov041's `ReleaseFinishedStageItems` and `DrawStageItems`. Now (`tools/gen/link.py`) the module's other references
to the address decide, then the one overlay with a symbol exactly there. Only these bindings changed in the whole link.

**Stop 103: a wide shift in the shooter stages**, found by the shift-trapping build: `GetRouteWaypointPlacement_0209661c` tests
`doneMask & (1 << index)` with an index of 32 or more; ARM gives 0 (the point is not done), x86 tested another point's bit. Patched
to the ARM result.

**New modes and overlays.** The Queen's Castle (the Crank Tower), the shooter stages (ov018, ov031, ov043, ov059, with the
Trickmaster three times), Olympus's Labyrinth (ov040) and turn battles (ov041, ov044): seven fought, with commands, a timed guard,
bug levels and EXP. The first battle's 2D is the same on the GPU as in the software reference (36 engine frames, 0 differ).

**Skipped by warps:** the walks past the Card Soldiers, the Rose Garden's portal maze, the sectors' climbs and System Sector A's
south room, and in the Labyrinth the walks between rooms and past the block walls that open at a lower bug level. These paths have
not been walked in the port.

**Gallery.** `traverse11` 9,300 (the old script's black shape) is the game's: the bug Large Body against the camera, whose glitch skin
flickers between black, blocky yellow and solid yellow; the software reference draws it too. Red command names on a cyan plate in
the Labyrinth are locked commands. Not compared with a DS: stage 3's view turning upside down (the HUD stays level).

Two layouts (`build/linux`, `build/linux-a`) give the same pictures at all 451 play-test shots and the same saves; the shift-trapping
build runs the whole chain clean with the same saves; the saves up to `traverse10.txt` are byte-identical to those from before the
branch, with `KHR_CHEAT` unset. `KHR_RENDER2D=check`: 0 of the shots' engine frames differ.

Open: Layer 01's exit (behind the north room's far-west block, which breaks at bug level 1, by the KH Wiki walkthrough) and the layers
below, then Agrabah.

## 2026-12-22: Wonderland: the Clearing's save, the Hedge Maze, the Bizarre Room and System Sector A (branch wonderland, decomp us-abi2 6ef5a07b5)

Run: the chain to `traverse9.txt` (now saves in the Clearing, ~75,230), then with a copy of its save `tools/input/traverse10.txt`
(saves in the Bizarre Room, ~15,580), then with a copy of that save `tools/input/traverse11.txt` (System Sector A to "Terminal
open!", ~10,100; no save yet). No new stops: nothing in Wonderland so far was a port bug.

**Scripts and tools.** Input scripts have no step limit now (`port/render/khr_script.c`, moved out of `khr_display.c`; tests in
`build/linux/script_test`) and take `include PATH [OFFSET]`; a run dumps up to 64 frames (play tests: 64 shots a script).
`KHR_TRACE_ACTORS`' `STG` lines add the stage actors' facing (`face`, the one `ApplyHitToEnemyGroup_020958f4`'s guard test
reads). The search harnesses are checked in (`tools/khrun.py`, `fightsearch.py`, `sneak.py`, `walk.py`, `flank.py`;
`docs/port/input_scripts.md` "Searching for inputs").

**The Clearing.** "Retrieve the Inkling!": the Inkling stands on a stack of blox in the south-east corner (5.2, 3.8, 12.2), two
held jumps up; Alice ("Find more Inklings!") and the save point by the north gate (a scene object of type 2: save points are type
2 in Wonderland's fields). Map icons: red circles are Inklings, blue circles people to talk to, the white square the save point.

**The Hedge Maze.** A Card Soldier that sees Sora stops him ("Halt! Who goes there!?") and sends him back. The six guards walk
fixed closed rounds (the `STG` lines; their slots change order, so tracks are chained by distance) at 0.025 a frame, faster once
an Inkling is found, and they see about 7 units ahead: `tools/sneak.py` plans in space and time on a half-unit grid, replanning
after every 40-frame leg. The Ace of Spades in the north-east is not hostile (a talk); an Inkling is in the north-west corner
(the KH Wiki walkthrough has the White Rabbit in the north-east; this one counted as 02/15). Source:
https://www.khwiki.com/Walkthrough:Kingdom_Hearts_Re:coded/Wonderland.

**The Bizarre Room's Large Body** (161 HP, a guarded front; Sora LV 2, 64 HP, about 5 a hit, 27 a hit taken): random patterns
lose 27 HP in the first 150 frames whatever they do; `tools/flank.py` (reading its facing, keeping behind it) took it to 68 HP
with no hit taken, `tools/fightsearch.py` finished it (~11,946, Sora at 19 HP). A game over in a field room reloads the room with
full HP (an earlier version won only after one). The red liquid grows Sora on the table; the full-size room's spawn groups (radius
~3.5) are walked round to the Doorknob ("Find the backdoor!"); its save point heals (64/64) before the save.

**System Sector A** (the backdoor on the table, reached from the floor by a chair: a running jump over its arm onto the seat,
then onto the table): three rooms whose layout differs between entries; the bug room's two bug baddies (one of 61 HP, a bug Large
Body of 154 HP) fall to attacking in place and to flank.py plus fightsearch.py. Ledges 3 high are climbed by a jump into a ledge
grab (Sora hangs, the camera turns to the wall, UP climbs; `tools/walk.py` does it). Open: the terminal is back in the entry room's
y 3 level (4.5, 3.0, -7.5), where its Soldiers and a 112-HP Heartless beat Sora at 20 HP, and a game over in a sector restarts the
floor.

**Avatar Sector.** Nothing new on its unlock this time (still: world 0x15's 13-floor sector sets session bit 0x380c, see traverse7).

**Main's sound merge.** After merging main (the ARM7 sound driver in C) the saves `traverse9.txt` and `traverse10.txt` write differ
from before in a few bytes (offsets 1777, 1784 and 10496, mirrored in the second copy, and the two SHA-1s); every play-test frame
is the same (0 of 345 shots changed) and `traverse11.txt` reaches the same last frame. Two layouts (`build/linux`, `build/linux-a`)
give the same pictures at all 345 shots and the same saves, and the shift-trapping build runs `traverse9.txt` to `traverse11.txt`
clean with the same saves and frames. Gallery: worth a look, `traverse11` 9,300 (a large black shape over the lower left of the bug
room, likely the camera inside a wall or the Large Body's body; not checked).

## 2026-12-22: the Keyhole's stages 2 and 3, the Guard Armor and Wonderland (branch keyhole, decomp us-abi2 6ef5a07b5)

Run: the chain to `traverse8.txt`, then with a copy of its save `KHR_INPUT=@tools/input/traverse9.txt` (now ends in Wonderland's
Clearing at ~70,000, "Retrieve the Inkling!"; no save yet).

**Stage 2's large Heartless is not a port bug.** New traces (`KHR_TRACE_HITS`, `KHR_TRACE_HP`, `KHR_TRACE_SCROLL`;
`docs/port/input_scripts.md`) show Sora's strikes reaching it (a Large Body, 95 HP, about 6 a hit): most are blocked by its
guarded front (`ApplyHitToEnemyGroup_020958f4`: `guardFront` with the hit in front of its facing), and its charges knock Sora
down against the screen's right edge (x 25), where the earlier tries stood attacking. Patterns that roll and jump round it win
(48 of 48 random ones). Its fall (trigger `dead_en1`) re-arms a dormant camera trigger (script command 02:2d,
`ClearSceneEntry_020bb424`) that sets the camera to follow only upwards: the stage goes on as a climb on rising blox to the y 24
level, where trigger `scr1` (shape 1, a cylinder of radius 5 at (20, 24)) restarts the scroll. Then the rooftops (pits cost
12 HP, falling blox crush), the goal's Soldier waves (end ~36,550), stage 3 (short) and the Terminus: a stair of prize blox
with Thunder Rain, Wind Spin and Blizzard Dart (the last taken is kept; the script takes Wind Spin, as the KH Wiki walkthrough
advises for the Guard Armor, and walks back under the stair), then the Guard Armor (253 HP; ~39,620-55,200).
Sources: https://khwiki.com/Walkthrough:Kingdom_Hearts_Re:coded/Traverse_Town, https://www.khwiki.com/Side-scrolling.

**Stop 98: crash after the Guard Armor.** "World complete!" plays, then the event script's panel command
(`ScriptCmd_OpenFieldPanelScreen_0208e7d0`, kind 4) called `OpenFieldSubScreenLayer_02071d6c`, which loads overlay 45 and
constructs a layer from the descriptor at 0x020c0800: a call through NULL. The C names it `data_020c0800` (no overlay); the
relocation is ambiguous (overlays 34 and 45) and the link took ov034's word. Its three siblings name `data_ov045_020c0800`.
Patched (`port/patches/ov001/OpenFieldSubScreenLayer_02071d6c.patch`), listed for upstream. After it: the Wishing Star, the
Keyhole sealed, the journal and Disney Castle scenes, Wonderland's Clearing ("Rescue the girl!": Shadows and Soldiers beaten
attacking in place, Alice, the Cheshire Cat, "Retrieve the Inkling!", ~69,500).

**The script.** Input scripts hold at most 512 steps (`SCRIPT_MAX`, `port/render/khr_display.c`), and no save is offered
between the Keyhole and Wonderland, so `traverse9.txt` is one long script (~240 steps): the rooftops and the boss are legs of
600 and 1,500 frames, each a few periodic lines from a parametric search (RIGHT/A/B/X/Y periods and phases) chained leg by leg
on the best end state; the large Heartless and the climb are random-search segments. The harnesses (scored from the new traces)
are not checked in. Sora is at 7 HP at the lowest in the Guard Armor fight: any change in how the game plays will need the
fights searched again.

The decomp is now the fork's `us-abi2`, which fixes the two chain walks of stop 97 in the C (and `func_ov001_020691d4`'s
`ReleaseTaskNode_02069030(node)`); the port patches for them are gone. The saves of `awakening.txt` to `traverse8.txt` and their
last frames are byte-identical before and after the bump, in both layouts. Two layouts (`build/linux`, `build/linux-a`) give
the same pictures at all 302 play-test shots (32 in `traverse9.txt`, 19 before; the only shot changed from the last run is
23,600, where the script now stops running right at 23,300), and the shift-trapping build runs `traverse9.txt` clean (the same
last frame). Gallery: nothing broken seen in the new shots.

## 2026-12-21: the pair blox, Louie and the Keyhole (branch traverse9, decomp us-abi 8e842b87d)

Run: the chain to `traverse7.txt`, then with a copy of its save `KHR_INPUT=@tools/input/traverse8.txt` (saves in the Second
District at ~32,450), then with a copy of that save `tools/input/traverse9.txt` (no save yet; ends in the Keyhole's stage 2 at
~23,600).

**Pair blox are not a port bug.** The decomp's design: a pair blox (field object mode 12 blue, 13 green; 14/15 before their
unlock flag) is pushed like a slider when hit (`PushFieldObject_020a3258`, the one hit, in the direction from Sora); only when
its sweep touches its partner (`MoveFieldObjectWithCollision_020a34fc`'s contact callback `OnFieldObjectBumped_020a3354`) does
`PairFieldObjects_020a37f0` pair them (state 1): they slide together along the other axis until lined up, the blue one settles
at the midpoint and becomes a prize blox, the green one goes (state 6). The tutorial says the same ("Both of these pair blox
will move if you hit them.", "Slide the blox up next to each other to turn them into a prize blox."; SuperCheats' guide:
"A Blue and Green Blox that when hit together become a Prize Blox"). Traced natively with the new `KHR_TRACE_FOBJ` (mode, state,
position and partner of every field object): pushed into its partner, each pair merges as the code says (floor 2's pairs A and
B, floor 3's). Hitting floor 2's blue blox from the north had moved it away from its partner, which is right.

**Floor 2's solution.** The grey wall (x -18..-12, z 7.5..9, top 12) that walls off the north-west half is four tall grey blox
(mode 2, static: they never fall) and, in one cell, pair C's green blox under a grey column 4.5 tall. Pushed north from the
south, the blue blox slides into the green one; the green one slides out from under the column to line up, they merge, and the
column is left floating 1.5 above the floor: Sora walks under it (y 6), through the wall. From there: the north-west y 8 level,
the y 10 level (a jump and ledge grab), the y 12 slab's north tongue (ledge grab), the y 14 top (spawn group 0's three bug
Soldiers, beaten with a pattern from a random search) and the link (~17,700, Sora LV 3). Floor 3 (moving metal blox, ENEMIES
0/8; the guide's "Start by pushing the Slider to the Red wall and using it to get to the Bounce Blox. Then across the Metal Blox
to the next upper area. Fall back to the ground and head up the ladder"): the slider pushed off the y 2 level into the y 4
level's corner, a ledge grab, a bounce blox to the north y 8 level, a 2x2 metal platform (y 6.5, shuttling along x every 560
frames) to the east y 8 level, spawn groups 3, 4 and 1 (two bug baddies each; group 2 holds none), the ladder to the south y 8
level (x -10.83..-10.17 at z 14.9) and group 0 by the terminal (~25,450). Rewards redeemed for EXP; the Second District repaired,
"Find Louie!": three floating metal blox (tops 3, 6, 9) up to a building's roof (11.8), Louie ("Obtained Blizzard.", "Take Louie
back to Cid's place!") and a save at the Second District's save point.

**Stop 97: the game froze entering the Keyhole.** In the First District (trigger `boss`) the stranger, the Mystery Pieces and the
Keyhole play; at the first side-scrolling stage's load (~5,300) the main loop never returned. The watchdog (`KHR_WATCHDOG=15`)
named `func_ov017_020a51c8` (ov017's stage objects, from `LoadStageObjectPhase_020a5288`): a walk down a chain of entries
(`next = func_ov001_0208635c(pool, index)`, until the index at +0x56 is negative) whose decomp calls the getter with the pool
alone; mwcc leaves the index, just loaded for the `< 0` test, in r1, so the ROM works, but a native build passes garbage and
loops forever (`IsActiveAncestorChain_020a50e4` walks the same chain with both arguments). Patched
(`port/patches/ov017/func_ov017_020a51c8.patch`), and `func_ov020_020a2878`, the same walk in ov020's stacked blocks; listed for
upstream. The saves of `awakening.txt` to `traverse8.txt` are byte-identical with the patches.

**The Keyhole.** Stage 1 (the Keyhole's 1st District) is won by running right while attacking, jumping and using the ability last
picked up (X), and holding the goal against three Shadow waves (trigger `end`, ~20,980); stage 2 (2nd District) starts at
~21,740. Its large Heartless at x 25 stops every pattern tried (30 random ones); stage 3 is the Guard Armor.

Two layouts (`build/linux`, `build/linux-a`) give the same pictures at all 289 play-test shots (35 new; the other 254 unchanged)
and the same saves; the shift-trapping build runs `traverse8.txt` and `traverse9.txt` clean. Worth a look in the gallery: floor
2's shots at 14,100 and 14,830, where the camera is right against a blox (a texture fills half the upper screen).

## 2026-12-21: the stair lane's backdoor and the slider blox (branch traverse8, decomp us-abi 8e842b87d)

Run: the chain to `traverse7.txt`, then with a copy of its save `KHR_INPUT=@tools/input/traverse8.txt` (no save yet; ends on the
sector's floor 2 at ~13,000).

**The way onto the stair lane.** After `pop_dbg2` ("Find the backdoor!") glitch blocks stand against the plaza's west wall by its
alcove (x -14..-12, z 0: tops 2 and 3, `KHR_PROBE_FLOOR`); jumping west up them (B every 40 frames while holding west) clears the
wall's top (3.6) and drops into the alcove (y 2), which opens onto the stair lane; the portal is examined from (-19.3, 3, -13.7).
The collision mesh (new `KHR_DUMP_MESH`, drawn by `tools/meshmap.py`) shows the lane bounded by the district's west wall (x -20.1)
and the plaza wall (x -17.1..-16.1); the earlier jump at z -2 was against the wall's full height.

**Stop 96: slider blox fell through every floor.** Floor 1 of the portal's sector ("SLIDER BLOX: you can move the blue blox ...")
had three slider blox (field objects of mode 9) sinking 0.1 a frame from their first frame, through blox and the mesh, forever
(y -100 by 10,000), so the room could not be climbed. A write watch on one's y named `MoveFieldObjectWithCollision_020a34fc`
(ov016); its sweep (`SweepWorldCollision_020364a0` -> `func_020351cc`) found nothing. The collision query reads the mover's
sweep delta and swept box from the shape it is handed (+0x20, +0x2c: `SweepActorMove_02097dc8` declares them as `SweptShape`);
the decomp keeps them in separate locals, where mwcc's stack layout happens to place them and GCC does not, so the sweep tested an
uninitialised box. Patched to one struct (`port/patches/ov016/`; listed for upstream). Mode 9 objects are the only callers here;
the saves of `awakening.txt` to `traverse7.txt` are byte-identical with the patch.

**Floor 1** (one room, "ENEMIES 0/1"; the bug Soldier is spawn group 0 on the y 12 platform of grey blox, which rests on a 2x2
pillar of grey blox; spawn group 1 is Shadows on the floor): break the column of bug blox (field mode 0) under the first slider,
push it (one cell a hit, in the direction Sora faces) west and south against a blox column of top 4.5, jump onto it and ledge-grab
the column, walk onto the y 5 level, push the second slider east until it stops by a grey column (top 9.5) and north beside it,
ledge-grab the column (+3 from the slider), jump onto the next (11) and the pillar (12), cross the third slider onto the platform.
The Soldier falls with attacks in place; "Link established!" turns the room blue and the terminal on the floor under the platform
becomes the link ("Exit this floor?", ~12,380). Sora reaches LV 2 here.

**Floor 2** (pair blox: a blue and a green star blox that move together; ENEMIES 0/3) is a big room of levels 0-14. The three bug
Soldiers are spawn group 0 on the y 14 top by the link (-4.5, 14, 1.5) (found by teleporting to each group: groups 1-4 hold
ordinary Soldiers). A reachability search over the probed levels (jumps up to 2, walls from the mesh) reaches levels 0-7.5 from
the start (floor 0 -> the east y 2 pocket -> under the y 12 slab's west edge -> the south y 4 level -> the west y 6 level and its
blox ridge, top 7.5) but not the north-west y 6/8/10/12 side: a wall of grey blox (top 12, x -18..-12 at z 7.5..9) separates them,
and the ladder (mesh entry `ladder`, face (-12.2, 9.1, 7.6) facing -x) is behind its east end. One wall column (-15.8, 8.2) rests
on the green pair blox (17) whose blue partner (18) stands at (-15.8, 6, 12.8); hitting 18 from the north moved it to z 14.2 and
left 17 in place. Not solved yet.

New debug aids (`docs/port/input_scripts.md`): `KHR_DUMP_MESH` (every collision face), `tools/meshmap.py` (the faces from above,
with `--act` for the actor slots), `KHR_PROBE_Y` with several start heights and `KHR_PROBE_STEP` (fine grids) drawn by
`tools/levelmap.py`, `KHR_TELEPORT` (put Sora somewhere; a stuck position if inside a solid) and `KHR_FREECAM` (look from
anywhere: a port patch in `camera_commit_projection_0202a814`). Runs that use the last two are not play-throughs.

**The Avatar Sector**: not reached; the code that fills stage 0x1a's level/floor count/layout was not met on this branch.

Two layouts (`build/linux`, `build/linux-a`) give the same pictures at all 265 play-test shots and the same saves.

## 2026-12-21: the second backdoor's sector, Cid and the Second District's glitch (branch traverse7, decomp us-abi 8e842b87d)

Run: the chain to `traverse6.txt`, then with a copy of its save `KHR_INPUT=@tools/input/traverse7.txt` (now saves in the First
District, ~17,870), then with a copy of that save `KHR_INPUT=@tools/input/traverse8.txt`. Main's Vita performance merge (13d973e)
is in: the saves of `awakening.txt` to `traverse6.txt` are byte-identical to the build before it.

**No new stops.** Everything below is game behaviour found with the traces; no port fault showed up.

**Stage 6's board** has four rooms (room 1 at the board's corner, room 2 above it, room 3 and room 4 to the right). The doors
are mesh entries `gate01`-`gate04`; a room's door record names the next room. "ENEMIES 0/3" counts *bug* baddies (enemies with
the black-and-yellow bug skin), not spawn groups: room 1's group 1 (a Large Body on the y 3 level, (6, 3, 3)) is one, room 3's
group 10 (two, on the y 5 level, (-3, 5, 3), reached by a ladder: a mesh entry of kind 7, face (0.1, 1.7, -1.4)) are the others.
A cleared bug room turns from red to blue. Room 2's groups 2-8 and room 4's groups 11-16 (all cleared once while exploring)
hold none; room 3's north door stays walled until its group 9 falls. With 3/3, "Terminal open!" marks the terminal in room 1
(1.5, 3, 1.5); the rewards offered 393 SP (Energy Bomb, Magic +1, Strength +1, Fire Edge, Round Blitz; redeemed for 40 EXP).

**Fights.** Sora (LV 2, 64 HP) loses most fights against the bug Large Body: a spawn group despawns when Sora goes past its
reset radius (15 units) and spawns again at full strength, and a game over restarts the *whole floor* (room 1, 0/3, SP 0),
not the room. The winning patterns were found by a random search harness (circle period and order, jump-attacks, lock-on with
R, dodge rolls with Y, start offset; a few hundred 2-second runs from one point, scored by the group's state 7 and the HUD's HP
bar read from the dumped frame): about 1 in 100 beats the Large Body with HP to spare; room 3's bug baddies fall to many
patterns. HP orbs from room 2's and room 3's fights refill some HP between rooms.

**After the sector**: "Go see Cid!" (save), Cid ("He wasn't in the Third District.", "Find Louie!"), the First District's terrace
gate01 to the Second District (triggers `pop_dbg1`, `pop_blo2`: glitch blocks over the walkway) and `pop_dbg2` (a box at (-9.0, 0,
-14.5)): "Find the backdoor!" again. The new strange portal is scene object type 3 at (-20.0, 4.0, -13.5), on a stair lane west of
the plaza's west wall (x -21..-18, y 2 at z 0 rising to y 5 at z -26, `KHR_PROBE_FLOOR`); the way onto that lane is not found yet.
The First District has no field triggers in this state (none print).

**The Avatar Sector** (stage table group 0x1a in `data_ov034_020bf970`, read from the ROM's ov034): 26 entries. Entries 0-19 come
in pairs: an even entry is a fixed board (values 1, map 150, the story sectors' kinds) and the odd one after it a boss floor
whose values (the floor's level) are 10, 20, ..., 90 and 99; entries 20-25 are the six variants that
`SetupStageParams_020bdf10` copies for the other floors (`0x14 + variant`), with a random layout from `data_ov034_020be9d8`. So
the session's level runs to 100 with a stage-table floor every tenth (the entry index is the caller's `level` argument, so the
caller must pass the pair index, not the floor). Group 0x15 has 13 floors with levels 77-99: clearing it at rank 13
(`CommitResultsRewards_020bd0a0`) sets session bit 0x380c, which session mode 10 then tests (no spawn delay, no stage-link reset in
`UpdateStageEventSpawns_02099c28`/`ResetStageLinksForSession_0209c430`): likely the unlock. Who writes the session's level,
floorCount, layoutIndex and variant for stage 0x1a is not in the identified C (`data_0206085c` is a scene-argument block that each
scene reads with its own struct).

Two layouts (`build/linux`, `build/linux-a`) give the same pictures at all 250 play-test shots and the same saves; the shift-trapping
build runs `traverse7.txt` and `traverse8.txt` clean (the same save).

## 2026-12-21: one codebase, main and the Vita spike merged (branch unify, decomp us-abi 8e842b87d)

`vita-spike` (the Vita and armhf builds, GPU 2D composition, one-screen layouts, widescreen, 60 fps interpolation, and x86
changes: SSE arithmetic, the Newton solver's float calls, the `DrawRotatedImageQuad` argument order) merged into main. The
only conflict was in `docs/tech_debt.md` (both entries kept); the code merged cleanly, main's banded GL quads, link stub
sizing, stage-table and shift patches included. Linux (`build/linux`, `build/linux-a`), armhf under qemu (`tools/arm.sh build`
and `test`) and the Vita (`tools/vita.sh build`) build; tool tests and `g3d_test` (57 of 57, also under qemu) pass.

The SSE build plays fights differently. Every script still reaches its end and saves but one:
- `islands.txt`: the Darkside fight (~54,000-87,000) goes otherwise and is still won; the save in the Second District has
  other prizes (730 munny, was 824). `traverse.txt` and `traverse2.txt` are unchanged in play.
- `traverse3.txt`: the blox tower now falls at ~23,500 (was ~14,800), so the old script left the sector mid-fight and saved
  nothing (and the scripts after it ran from the wrong save). Re-walked: circling and attacking to 27,000 (margin), then UP+LEFT
  into the room's east corner (23.2, 0, 5.4), wherever the fight left Sora, and from there west and north to the terminal's
  platform; Dewey's event ends at ~31,120 (the A presses stop at 31,080 so that none fall in the field) and the walk to the
  save point starts at 31,500 (save ~33,040).
- `traverse4.txt` to `traverse7.txt` run unchanged from the new save and give the same pictures at their ends as before.

219 play-test shots, all with their one-screen views; `build/linux-a` gives the same pictures at all of them and the same
save after every script. `KHR_RENDER2D=check`: 0 of 438 engine frames differ; `KHR_RENDER3D=check` as before the merge (e.g.
`traverse5` worst 3,373 pixels by more than 4 steps).

## 2026-12-21: the Third District's second wave, the stranger and the new backdoor's board (branch traverse6, decomp us-abi 8e842b87d)

Run: the chain to `traverse5.txt`, then with a copy of its save `KHR_INPUT=@tools/input/traverse6.txt` (now saves in the
First District, ~15,340), then with a copy of that save `KHR_INPUT=@tools/input/traverse7.txt`.

**Damage is not a port bug.** A trace of `ComputeDamageAmount_020a766c` (the player's side) in the second wave: difficulty
index 1 (`GetSessionStateFlags2Bit`, session +0x2878; table `data_ov021_020b4de4`: offset 0x280, scales 0x100/0x280,
element 0x1000), Sora's defence 31; a Red Nocturne's hit (34.6) costs 5 HP, the Large Body's (56.6) 11, the Soldiers'
(34.0-42.5) 5-7, by `(offset + scale * (amount / defence - 1)) * amount` worked by hand; burn ticks of 1. 64 HP is about
thirteen hits, as on the DS. No difficulty choice is offered at New Game; the stats are 31 each at LV 2.

**The second wave** (trigger `enemy2`: group 2, the Large Body, and groups 3-6 at y 2, Red Nocturnes, one at a time with
four lives each) is won by circling (LEFT then UP for 60 frames each) while attacking: Sora takes four hits and the last
Red Nocturne falls at ~12,900. Attacking in place, jumps (B then A), Quick Blitz, rolls, guard and R lock-on all lose (the
Red Nocturnes fly out of reach of a standing combo). Found with a small harness that runs a pattern from frame 9,900 and
reads Sora's HP and the spawn groups from the traces (3 s a try). Then the stranger ("Follow the stranger!"), gate07
(19.9, 1.5, -1.7) to the Second District ("There he is!", "Hey! I'm talkin' to you!"), the First District ("Find the
backdoor!") and a save at its save point (~15,340). A strange portal now stands at the plaza's north end (0.9, 0.9, 35.4).

**Stop 95: crash in the LZ decoder entering that portal.** `BuildBoardLayout_020b5828` (ov024, the system sector's board of
rooms) opened entry 150 of the board's archive, which is no LZ file (a size of 5.5 MB, a NULL buffer): tile 3 had kind 31.
`FillRandomEmptySlots_020b6188` asks `PickRandomSetBit` for more tiles than free kinds, gets -1 and does `mask ^= 1 << -1`:
ARM's LSL by a register shifts by the low byte (255: 0, the slot stays empty), x86 by the low five bits (1 << 31), so the
next pick was kind 31. Patched to the ARM result. A build with `-fsanitize=shift-exponent -fsanitize-trap=shift-exponent`
(no libubsan in the container: a trap, SIGILL, at the first bad shift) found that one and `WritePackedBits_0202d560`
(`value >> bitCount` with 32 or more: harmless for the zero written today, patched too); the whole chain to `traverse7.txt`
runs clean under it now.

**Why the board asked for 22 tiles: bogus relocations in the stage table.** Build A (`-falign-functions=32`) then hung on a
black screen in the same sector: `RerollBoardSlots_020b5f0c` takes its tile count from the stage's `bonusA`/`bonusB`
(`SetupStageParams_020bdf10` copies them from the StageEntry table at `data_ov034_020bf970`, 0x28 bytes an entry), and
those bytes (04 04 0a 02 and the like) look like ov001/ov015 addresses, so the decomp's data units
(`Data_ov034_020bf972`, `Data_ov034_020bfc80`) name them as `data_ov001_020a0404` etc.: natively host addresses, so the
count was pointer bytes (22 here, -86 in build A). The DS relocation list (`relocs.txt`) has the same false entries, so
`tools.gen datarelocs` did not see them. Patched to the literal words, as `Data_ov034_020be960`/`020c054c` already were.
Stage 6 now has a smaller board (four rooms on the map) and "ENEMIES 0/3" (it was "0/10" with the bogus counts).

**And a link fix that the patch needed.** With nothing naming `data_ov001_020a0303` any more, the ROM-filled stub for ov001's
controller state table (`data_ov001_020a02f8`, five function pointers) was sized up to that bogus symbol (11 bytes), so states
3 and 4 called NULL (`UpdateActorController_020980fc`, `islands.txt` at ~51,600). `tools.gen link` now sizes a data stub past
a DS symbol that falls inside one of its pointer words (new test); only that table changed.

Furthest point (`traverse7.txt`): the portal (Examine, "Enter this strange portal to investigate?", Yes), the sector (stage
6, "Defeat all the bug baddies in the room!", ENEMIES 0/3) and the first room's Shadows (group 0, ~4,000-5,700). Not yet: the
y 3 level's group 1 (6, 3, 3), the bug baddies and the three other rooms.

**The Avatar Sector.** `SetupStageParams_020bdf10` treats stage 0x1a apart: its level and floor count come from the session
(`data_0206085c`: level, floorCount, layoutIndex, variant, hasBonus, seed); every tenth level takes its entry from the stage
table, the others a random layout (`data_ov034_020be9d8[layoutIndex]`) and entry `0x14 + variant`. That fits a 100-floor
sector (the floors' boards come from the same ov024 random fill fixed here). `CommitResultsRewards_020bd0a0` sets session
bit 0x380c when world 0x15 is cleared at rank 0xd. Not reached in play yet.

Two layouts (`build/linux`, `build/linux-a`) give the same pictures at all 217 play-test shots and the same saves; the 197
older shots are unchanged.

## 2026-12-21: the backdoor sector's floor 3, the Third District and the GL quad interpolation (branch traverse5, decomp us-abi 8e842b87d)

Run: the chain to `traverse4.txt`, then with a copy of its save `KHR_INPUT=@tools/input/traverse5.txt` (now saves in the
First District, ~19,470), then with a copy of that save `KHR_INPUT=@tools/input/traverse6.txt`.

**No new stops.** One renderer fix (below); the rest is game behaviour found with the traces.

Furthest point (`traverse5.txt`, then `traverse6.txt`):
- Floor 3 of the backdoor sector, from "3/9": the ring's south staircase of blox (x 0.8, tops 7.5, 9, 10.5), a high jump
  (a long B press rises ~4.6) to the blox at x 5.2 (top 13.5), the y 15 row at z 17.2, then a column of ghost blox at
  x 11.2 (solid 240 of 480 frames) north over a stack at z 11 (top 16.5) to the y 12 level; Sora climbs a 1.5-unit step
  by himself when walking into it. The y 9 "platform" is a 5x6 grid of blox at (0.8-8.2, 7.5, -5.2..0.8): dropping onto
  it spawns its group; a jump and ledge grab north at x 6.6 lead back up. Groups at (7.5, 12, -14) and (-4.5, 12, -13.5),
  "Terminal open!" (9/9, ~15,720), the terminal (10.5, 12, -19.5), the rewards (678 SP: Wizard's Armlet, Strength +1,
  HP +2, Heat Dash, Quick Blitz; redeemed for 68 EXP), the First District ("It worked! The door's back to normal.",
  "Search the Third District for Louie!") and a save at its save point (~19,470).
- `traverse6.txt`: gate01 back to the Second District, trigger `pop_blo1` (glitch blocks), the y 3 walkway's east
  railing is a wall (the way down is over its west railing and along its top to the plaza), gate03 (13.9, 1.3, 25.3),
  open now, to the Third District (room 3, ~5,100); trigger `go_ev600` (a box at (2, 0, -7) on the plaza): "Louie! Are you
  there?", "Defeat the Heartless!". The first wave (spawn groups 0 and 1, Soldiers with four lives each) falls to
  attacking in place (~9,900). The second wave (`enemy2`: a Large Body and four groups of four) kills Sora at ~11,300-
  11,700 with attacking in place, circling, or circling with Quick Blitz: he is LV 2 (64 HP, 1,298 EXP, next level at
  1,479). Game over restarts at the Third District's entrance. The script stops at the first wave's end, without a save.
- A brief black bottom screen in fights (e.g. `traverse5` 14,900) is MASTER_BRIGHT B at 0x8010 while the bottom screen
  turns to the Keyblade's level tree: the game's fade.

**3D: GL against the software reference in system sectors.** The reference (`gpu/gpu3d.c`) is right: it interpolates
along a polygon's left and right edges, then across each row, as the DS does; the GL renderer drew each polygon as one
triangle fan. For a quad whose texture coordinates or colours over w are not one plane on screen (the sectors' circuit
walls and floors are textured trapezoids: one wall quad's s/w missed the plane of the other three vertices by 2.8%, 20
texels at s ~ -740) the fan puts the texture up to 20 texels off along the diagonal. Fixed in `render/khr_gl3d.c`: such a
polygon (four or more vertices, attributes not planar to a 16th of a texel or colour step) is cut into bands of at most
two pixel rows between its vertices' rows, the cut points interpolated along its edges as the DS does; planar polygons stay
one fan (about 40% of the polygons in a sector frame are cut; 2,600 fan vertices become ~10,000). With the play tests'
shots: `traverse5` far pixels (more than 4 steps) 10,300 -> 3,373 at worst, `traverse3` 52,821 -> 12,037 in total,
`islands` 36,238 -> 8,345, `awakening` 5,667 -> 3,927. What remains: single texels at minified distances and polygon
edges (rasterisation rules), 1-2 step colour rounding, and the bilinear-against-linear error inside a band (1 row gives
little more). New `g3d_test` case: a quad with one red corner (9,594 pixels off as a fan, within tolerance banded).

Two layouts (`build/linux`, `build/linux-a`) give the same pictures at all 197 play-test shots and the same saves; the
changed older shots differ only in their 3D (the banding). The Avatar Sector (100 floors) has not come up; the decomp's
"avatar" names are the tag mode's profile card avatars, not the sector.

## 2026-12-21: the First District, Cid and the backdoor's system sector (branch traverse4, decomp us-abi 8e842b87d)

Run: the chain to `traverse3.txt`, then with a copy of its save `KHR_INPUT=@tools/input/traverse4.txt` (saves at the
First District's save point, ~10,780), then with a copy of that save `KHR_INPUT=@tools/input/traverse5.txt`.

**No new stops.** Everything below is game behaviour found with the traces; no port fault showed up.

Furthest point (`traverse4.txt`, then `traverse5.txt`):
- `gate02` (a face at (-10.1, 4.8, 34.5) by the Second District's save point) leads to the First District's upper
  terrace (y 6.4). Its doors: `gate01` (back) and `gate08` (17.8, 5.3, 8.4), the Third District's door, closed; trigger
  `3rd_str` in front of it: "Huh? The door won't open."; a townsman: "You'll have to go through the Second District to
  get to the Third. Take the north door." (the Second District's `gate03` stays closed and says "I need to head back
  to Cid's." for now).
- Cid's place is his counter on the plaza (y 2.4), not a door: Talk from (2.0, 2.4, -5.0) facing -z starts the event
  (Cid, Dewey, Huey, a glitch block, "Search the Third District for Louie!", ~8,000). Then trigger `blockage` (a box at
  z -28.5 on the terrace) turns `gate01` into a wall ("Must be a glitch...", "Find the backdoor!", ~9,300); the
  terrace's door at z -19 is now a strange portal (scene object type 3 at (0.0, 7.4, -18.7)). `traverse4.txt` saves
  at the First District's save point (-8.0, 0.1, 0.5) before entering it.
- The portal's system sector has three floors. Floor 1: a bounce blox (top 1.5) by the start; bouncing on it reaches
  a y 7 platform's edge (ledge grab), a second bounce blox the top (y 14.5), where the one counted bug baddie spawns.
  Floor 2: two staircases of ghost blox (each solid for half of a 360-frame cycle, the steps a quarter cycle apart;
  read with the new `KHR_PROBE_REPEAT`) from a y 3 ledge to a y 10.5 walkway and on to the top (y 15). Floor 3
  ("0/9"): ground, a ring at y 6 (reached from a row of bounce blox at x -8.2), a y 9 platform and a y 12 level with
  the terminal (10.5, 12.0, -19.5); five spawn groups. `traverse5.txt` stops at "3/9" (~11,950) after three groups.
- Shadow groups in system sectors fall faster to attacking in place (A every 12 frames, no movement) than to the
  circling pattern: floors 1-3 here in 500-800 frames each. The same in `traverse3.txt`'s blox tower ends the fight at
  ~12,800 instead of ~14,900 (checked, not adopted: the walk after it would need re-doing).

Floor-probe additions: `KHR_PROBE_Y` (rays from a fixed height) and `KHR_PROBE_REPEAT` (probe every traced frame).

Two layouts (`build/linux`, `build/linux-a`) give the same pictures at all 175 play-test shots and the same saves; the
135 older shots are unchanged. `KHR_RENDER3D=check`: in `traverse5.txt` all 22 3D frames differ, the worst by
33,768 px (10,300 by more than 4 steps), more than elsewhere (the worst before: 8,456 in `traverse3.txt`'s sector);
the system sectors' large grid surfaces, not looked into. The Avatar Sector (100 floors) has not come up.

## 2026-12-21: the Alleyway's door to "Take Dewey back to Cid's place!" (branch traverse3, decomp us-abi 8e842b87d)

Run: the chain to `traverse2.txt`, which now goes on through the Second District and saves at its save point
(~12,150), then with a copy of that save `KHR_INPUT=@tools/input/traverse3.txt` (`docs/port/input_scripts.md`).

**No new stops; the missing door was a wrong place, not a port bug.** Room exits are faces of the stage collision
mesh, not script triggers: a face links to the mesh's named entries, and one whose kind list holds 1 is a door
(`UpdateTriggerWallContact_0206ce78`: push against it for a moment, then ov028 changes room). Door entries are
`gateNN`, opened and closed by `SyncDoorMeshState_020671e0`. Traced with the new `MSH`/`FCE` lines of
`KHR_TRACE_ACTORS` and a temporary print in the wall-contact code (not kept): the Alleyway has one door, `gate06`,
a face at (-4.0, 2.0, 19.7) facing -x beside the spawn point (record: to room 2, the Second District); it is open
the whole time. The earlier tries pushed at (-5.6, 1, 14.2) and the north gate, which are not doors. The door Dewey
runs to in his event is not in the Alleyway: "Go after Dewey!" leads back to the Second District.

Furthest point (`traverse2.txt`, then `traverse3.txt`):
- the Second District (~5,384): Dewey's event in a separate event room (0x28), "Defeat the Heartless!": four
  spawn groups and enemy12 (Shadows and a Soldier), won by circling and attacking (~9,146); Dewey's events (dc_st1):
  a grey block shown dropping in, "Find the backdoor!" (~10,565); the walk up the stairs and the y 3 walkway to the
  north terrace and a save at the save point (-5.1, 3.0, 30.3).
- `traverse3.txt`: down to the ground, the strange portal by the west building (scene object type 3 at
  (-14.4, 0, -3.8)), its system sector: one floor, one bug baddie, a tower of eight blox ("Core Blox", actor slots
  5-12) that forms ~4,400 and walks the floor; attacks score but its HP bar moves only late, and circling and
  attacking clears it at ~14,800 (about 10,000 frames). "Terminal open!", a ledge grab onto the terminal's
  platform, the rewards (1,141 SP, redeemed for 115 EXP), back in the Second District: Dewey's event, "Take Dewey
  back to Cid's place!" (~19,070) and a save at the same save point (~20,640).
- The Second District's `gate03` (at (13.9, 1.3, 25.3)) stays closed and triggers `3rd_str`/`3rd_str2` are armed
  in front of it (the Third District); `gate02` (upper level, by the save point) leads to the First District, where
  Cid's shop is: the next leg.

Input-script note: a press's hold ends at its range's last frame (`3290-3350/30` makes the last press one frame long,
and the Examine missed); give the range room for the hold.

Two layouts (`build/linux`, `build/linux-a`) give the same pictures at all 135 play-test shots; the 98 older shots are
unchanged. The Avatar Sector (100 floors) has not come up; system sectors so far are single portals in the story.

## 2026-12-21: the Alleyway to Dewey (branch traverse2, decomp us-abi 8e842b87d)

Run: the chain to `traverse.txt`, which now saves at the Alleyway's save point (~13,540), then with a copy
of that save `KHR_INPUT=@tools/input/traverse2.txt`.

**No new stops.** Furthest point: Dewey found on the Alleyway's raised walkway, his event, "Go after
Dewey!" (~4,550) and the walk back down (~4,950). Two layouts (`build/linux`, `build/linux-a`) give the
same pictures at all 98 play-test shots.

What the route needed (game behaviour, not port faults):
- The Alleyway has a save point (scene object 0, type 2, at (-2.0, 1.1, 28.0)) by its south wall, so the
  Alleyway's scripts start from a save there (`traverse.txt` ends with it).
- Trigger `ev_vo3` (02:06 box at (-5, 5, -10), half-extents (2.5, 1.5, 5)) is a ledge at y 4 on the walkway's
  east side (x -7..-6, z -17..-5), next to a raised walkway at y 5 (x -5..-3, z -31..25) where Dewey stands.
  Sora jumps 2 units, so the way up is a one-high bug blox at (-8.8, -9.1) (top 2.5), the ledge, then the
  raised walkway. `traverse.txt` used to smash those blox with its A presses; `traverse2.txt` walks the
  walkway's east side without attacking. The levels came from the new `KHR_PROBE_FLOOR` (the game's
  `QueryStageFloor_020983a0` over a grid, `docs/port/input_scripts.md`).
- Bug blox stacks fall a block when the bottom one is smashed (the five-high stack by the save point).
- The ladder at the top corridor's east end (9, -36.2) stops at y 8.2: `UpdateWallSlide_020cba24` (the
  ladder state) climbs only while `IsForwardPathBlocked_020c847c`'s raised probe hits a mesh of kind 7
  ("ladder") or nothing, and above y 8.2 it hits a plain wall (no named mesh). Jumping off returns to the
  ground. Taken as the stage's data (checked by a temporary print in the probe, not kept).
- After "Go after Dewey!" no new range trigger is armed in the Alleyway (`dewey2` fires at once); the event
  shows Dewey at a large dark double door beside cyan windows and a green statue. Walking into the
  "Second District" door on the east wall (-5.6, 1, 14.2) and the barred gate at the walkway's north end
  does not change room. Next: find that door (another exit, or an Examine).

## 2026-12-20: Traverse Town to the Alleyway (branch traverse, decomp us-abi 8e842b87d)

Run: `awakening.txt` with a blank save, `islands.txt` with a copy of its save (now on to the Second
District's save point and a save there, ~92,260), then with a copy of that save
`KHR_INPUT=@tools/input/traverse.txt` (`docs/port/input_scripts.md`).

**Enemies were invisible in Traverse Town** (stop 94). The Shadows and the Large Body in the Second
District showed only their lock-on reticles and HP bars; `KHR_RENDER3D=check` agreed (the polygons were not
in the list at all). Grouping a list's polygons by the caller of each BEGIN (`KHR_TRACE_GX_BT=40`) showed
that in the System Sector the enemies are drawn from `UpdateActorSlotsAndBillboards` through
`UpdateStageEventTracking`, and in Traverse Town that call never came: the stage actor's slot callback
(`TryTriggerActorEvent_0209256c`) runs only when the slot passes the view test
(`IsWithinPlaneSet_0203e958`), and it failed for an enemy in plain view: every one of the four plane
normals pointed along the view direction. They come from `Camera_UpdateViewAxes_020c0c34`, which takes
the camera's axes from the view matrix through `MTX_Copy43To33_01ff913c`; that routine's assembly
transposes (it is NitroSDK's `MTX_Transpose43To33`), and the port's HAL C copied. The planes faced the
wrong way, so enemies were drawn only where the wrong test happened to pass (the System Sector's small
rooms) and, since the same callback updates them, behaved differently too.

The fix changes how fights go from the first battle on: `awakening.txt` needed a new walk to the save
point, `islands.txt` a new floor 2 in the System Sector (by spawn group: ground and y 2 levels, then y 4,
then y 6, ending in a corner), a walk on the bridge that ends against the deck's wall, and jumps in the
Darkside fight (A alone lost phase e1b to the dark orbs at ~72,950: Game Over, Continue). Its Traverse
Town part is unchanged and it now saves in slot 1 at the Second District's save point.

**Traverse Town, from that save** (`traverse.txt`; dumps: top screen; bottom as said):
- ~2,400: the save point by the door from the First District; north past the fountain, a stack of bug
  blox smashed (~2,900), the plaza's north wall; east to trigger `find_hu1`, then `find_hu3`: "Huh?";
- ~4,100-4,600: Huey and three Shadows ("Defeat the Heartless!"), the level-up tree (Medic, Magic
  Upgrade, ...); 5,960-10,280: three waves (`enemy01`-`enemy03`) with two Large Bodies and Shadows. A
  alone, jumps or Quick Blitz hit the Large Body's front and Sora falls (~8,100: back at the save point);
  circling while attacking wins;
- ~10,300-11,150: Huey's event, "Head to the alleyway!"; 11,400 trigger `rogi_ura` in the alley west of the plaza: "That must be the place." (the
  door); a Soldier wave;
- 12,364: through the door on the west wall by the fountain: the Alleyway ("Hallo? Anybody there?",
  "Find Dewey and Louie!"); bug blox, triggers `ev_vo1`, `ev_vo2` and Shadows down the alley, the top
  corridor east to its far end (~16,200).

Not found yet: where Dewey and Louie are. The full map shows raised platforms east of the alley's walkway
and bug blox on them; the one trigger still armed in the room is `ev_vo3`, a box at (-5, 5, -10) on such
a platform (y 5).

Two layouts (`build/linux`, `build/linux-a`) give the same frames at every dump checked (awakening 34,800,
islands 93,300, traverse 4,600-16,200) and the same saves. `KHR_RENDER3D=check` in Traverse Town: a few
hundred pixels differ by more than 4 steps (edges), as before.

| # | Stop | Where | Fix |
|---|---|---|---|
| 94 | enemies in Traverse Town not drawn (reticle and HP bar only) and not updated as on the DS | the view-frustum test (`IsWithinPlaneSet_0203e958`) culled them: `Camera_UpdateViewAxes_020c0c34` reads the camera's axes through `MTX_Copy43To33_01ff913c`, whose assembly transposes; the HAL C copied | `port/hal/gx_mtx.c`: transpose; the scripts re-walked for the fights that follow |

## 2026-12-20: Destiny Islands to Traverse Town (branch islands2, decomp us-abi 8e842b87d)

Run: `awakening.txt` with a blank save, then with a copy of its save `KHR_INPUT=@tools/input/islands.txt`
(`docs/port/input_scripts.md`). New: `KHR_TRACE_TRIGGERS` (the field's event triggers), `KHR_TRACE_ACTORS`
also lists scene objects (`OBJ`), stage actors (`STG`) and enemy spawn groups (`SPW`); `python3 -m
tools.gen datarelocs` (data-unit pointers against the ROM's relocations).

**How Tidus was found.** Not a port bug: the route was missed. `KHR_TRACE_SCRIPT` (now with all operands)
showed the field script's trigger setup: command 02:06 makes a range trigger (room, place, shape, extent)
and 02:0a binds an event script to it; `KHR_TRACE_TRIGGERS` showed which had run. After "Track down Tidus!"
the only armed one was `e9`, a box at x 6.5-13.5, y 4-8, z -4..-3: the seaside shack's raised deck,
reached from the ledge north of the beach up a plank ramp. There the stranger walks through an invisible
door in the shack's wall; Examine opens a portal to a system sector (two floors of Shadows, a rewards
screen); leaving it ("Redeem for EXP") fixes the glitch and brings back the bridge from the deck to the
paopu islet south of the beach (the separate area on the full map), where trigger `e5` starts Tidus's
event. The Secret Place and the far-west dead end had nothing armed.

**Dumps from `islands.txt`** (top screen; bottom as said):
- ~15,750: the stranger at the shack ("Invisible door? Is that another glitch?"); 17,550 Examine at the
  wall: a red glitch portal, "Enter this strange portal to investigate?";
- 18,500-21,200: the system sector, floor 1 (red grid room, "Defeat all the bug baddies in the room!",
  three Shadows, LV 2, the room turns blue: "Link established!"), the terminal, "Exit this floor?";
- 21,300-31,800: floor 2 (15 Shadows in four spawn groups on three levels, LV 3), the terminals
  tutorial; 31,900-32,700 the REWARDS screen (Power Armlet, Strength +1, ..., "Redeem for 63 EXP");
- 32,800-33,700: back on the island, "Debugging a system sector fixes a glitch...", the bridge;
  35,370-38,540 Tidus ("Man, did you see that?", "All right, you're on!"), his battle ("Defeat Tidus!",
  the item commands tutorial); the waterfall; "Track down the stranger!";
- 41,290: the Secret Place: the stranger, Disney Castle (Mickey, Donald, Goofy, Jiminy), "There is a road
  you must take", the keyhole sealed with the Keyblade; 48,300 the Storm-tossed Island: "Defeat the
  Darkside!" (score, three phases), won at ~80,240; Disney Castle;
- 87,000: the Traverse Town title card; 89,500 the First District with Cid: "Search the Second District
  for the triplets!".

Two layouts (`build/linux`, `build/linux-a` with `-falign-functions=32`) give the same frames at every
dump checked from 15,750 to 89,500 and the same save; `awakening.txt`'s save is unchanged.

| # | Stop | Where | Fix |
|---|---|---|---|
| 92 | stub `func_ov034_020ba3e0` (entering the portal) | `SetSessionState_02063200` -> the state machine's init -> `func_ov034_020bddf0` (named `MobiClip_SrcOpen`) -> `Obj_Construct` -> the results scene class's init: the largest unmatched US function (1,972 bytes) | gap fill from EU `InitResultsScene.c` (same size; its 40 relocations pair with the US ones, which gave the 33 bindings), its two BSS pointer slots made declarations by a patch on the EU source (`port/gapfill.json`, `port/patches/ov034/InitResultsScene.patch`; `tools/gen/patches.py` now takes `eu/` targets) |
| 93 | (found by the new check, not seen yet) four copies of NNS G2D's BG size table held a host address | the redirect's register-in-initialiser rule turned the word 0x04000002 (halfwords 2 and 0x400) of `data_02053034`, `data_0205301c`, `data_0205557c`, `data_02055594` into `KHR_HW_U` | a data unit's register-looking word stays a number unless its whole brace list is register addresses (`data_020530d4`, the BG control registers, stays); `tools.gen datarelocs` finds no other data-unit pointer without a DS relocation (2,092 checked) |

## 2026-12-20: layout-independent runs and Destiny Islands to "Track down Tidus!" (branch islands, decomp us-abi 8e842b87d)

Run: `awakening.txt` with a blank save as before, then with a copy of its save
`KHR_INPUT=@tools/input/islands.txt` (`docs/port/input_scripts.md`). New switches: `KHR_TRACE_PLAYER`,
`KHR_TRACE_ACTORS` (positions for walking scripts), `KHR_DUMP_ARENA`, `KHR_WATCH_FROM`.

**Runs no longer depend on the link's layout.** A fresh build of main (same commit, another worktree)
did not follow `awakening.txt`: the first battle left Sora elsewhere, the save point walk missed and the
run was still in the save menu at 34,800; a build with `-falign-functions=32` parted from the plain one
at frame 9,798, and the Vita spike saw the same with 4 KiB of unrelated data. Comparing two layouts'
main arenas (`KHR_DUMP_ARENA`) found the first differing word (the sound listener of the field camera),
and a print in `InterpolateFieldCamera` showed `EvaluateInterpolationCurve`'s case 5 reading
`data_0205356c`, the 4096-entry sine table, and getting different values (-20783 vs 3793, outside
the table's range) in the two builds. Stop 89 below; after it the two layouts and a build with
`-ftrivial-auto-var-init=zero` give the same frames all through `awakening.txt`, and `awakening.txt`
was walked again (the battle ends elsewhere with right sines).

**Destiny Islands, from the save** (`islands.txt`, dumps: top screen; bottom as said):
- ~6,500: the field; "The map" tutorial. Its bottom screen is black on purpose: the event script holds
  engine B's master brightness at 0x8010 (`ScriptCmd_UpdateScreenBrightnessFades` writes it every frame,
  `KHR_WATCH` on 0x0400106c) until the event ends; dismissing the tutorial ends it and
  `UpdatePanelScene` fades the map in within ~30 frames (as in the Station of Awakening, where the
  tutorials came during field play). Not a bug, not a fade in progress;
- 7,000-8,240: Selphie ("Sora, where have you been!?", "could you do something about these blocks?"),
  the blox tutorial; 8,390-8,600 the five red-black bug blox east of her smashed (gone from the map).
  Talking to her again asks "You got rid of the blocks?" (Yes: "you haven't even made a dent! No prize
  for you": optional, more blox wanted);
- 8,920-10,130: Wakka's event (the special block up on the stone blocks), the auto-jump tutorial;
  "Investigate the special block!";
- 10,190-10,840: a ledge grab onto the pier, auto-jumps along the stone blocks (y 4.5), three hits on
  the prize block: "Obtained HP +2", the blox types and rare prize blox tutorials;
- 11,320-12,400: back to Wakka; "Install your new chip in the Stat Matrix!"; 12,640-13,660 the Stat
  Matrix (the CPU pulses bright: stop 90), HP +2 installed in the slot after Dodge Roll (HP 62 -> 64),
  "Learned Scan.";
- 14,040-14,950: Wakka: "Track down Tidus!"; 15,100-16,030 the cliff path north (ledges, the pier, a
  prize block on the way) to the Secret Place, Sora walks in (~16,100: the cave, its door).

Not found yet: where Tidus is. The full map (SELECT) shows a separate area south of the beach (blox
in it, at about x 8-25, z 24-30) with no visible way there from the beach's shore (z 14.7 is the edge);
the Secret Place and the dead end with a special block at (-39, -1) were tried. Touch was not needed.

| # | Stop | Where | Fix |
|---|---|---|---|
| 89 | runs part with the link's layout (Sora's battle, the field camera at 9,798) | (1) the redirect rewrote words of data-unit tables written as `(void *)0x...` that only look like hardware addresses: 89 entries of the sine table (`Rodata_arm9_02053b2c.c`, s16 pairs such as 0x07FE 0x0804), the bit-count table `data_02052c08` (0x06060606), 131 words of an ov002 table and 4 of an ov034 one became `KHR_HW(...)` host addresses; (2) the decomp names five such words as symbols (`data_ov015_02080202` in the sine table at 0x0205356c, `data_ov015_0208020e`, two in ov002's 0x0206af0c, five in ov034), which the link turns into host addresses | redirect: a data unit's table element `(void *)0x...` stays a number (`tools/gen/redirect.py`, test); patches `arm9/Rodata_arm9_02053468.patch`, `Rodata_arm9_02053b2c.patch`, `ov002/Rodata_ov002_0206af0c.patch`, `ov034/Data_ov034_020be960.patch`, `Data_ov034_020c054c.patch` (the literal words) |
| 90 | the Stat Matrix's CPU (and the installed chips) pulse to black | highlight-shaded polygons (DISP3DCNT bit 1, polygon mode 2) multiplied the texel by the toon colour; highlight multiplies by the vertex colour and adds the toon colour (DeSmuME's rasteriser); the matrix animates a dark toon table | `port/gpu/gpu3d.c`, `port/render/khr_gl3d.c` |
| 91 | after the Secret Place the top screen's 3D shows only the sky or nothing on most frames (3-12 polygons of ~500) | the ov046/ov047 follow camera's tracking target diverged (eye x 7065 -> 194 million, back to small every ~36 frames): the camera code reads the sine table at the corrupted entries | stop 89 (the lists hold ~517 polygons every frame after it) |

## 2026-12-20: the Station of Awakening to Destiny Islands, a save and a reload (branch awakening, decomp us-abi 8e842b87d)

Run: `KHR_HEADLESS=1 KHR_SAVE=build/run/t.sav KHR_INPUT=@tools/input/awakening.txt KHR_DUMP_FRAME=N build/linux/khrevita <rom>`
(a blank save; the script saves in slot 1), then with a copy of that save
`KHR_SAVE=build/run/c/t.sav KHR_INPUT=@tools/input/continue_awakening.txt` (`docs/port/input_scripts.md`).
Two runs of one script now give the same frames (stop 86) and the same save file.

**The first mission is played to Destiny Islands, saved and reloaded.** Dumps from `awakening.txt`
(top screen; bottom as said):
- 26,700: the main menu (Stat Matrix, Command Matrix, Gear Matrix, Config, Debug Reports, Tutorials;
  Sora's model; the stats panel below);
- 26,950-27,500: the Stat Matrix board on the bottom screen (CPU, slots, the Proud/Standard/Critical
  dial) with its tutorials ("The Stat Matrix", "CPUs", "Installing chips"), the stats on top;
- 27,550-27,700: the chip list ("Level Up x1"), the preview (LV 1 -> 2, HP 60 -> 62, Strength,
  Magic and Defence 30 -> 31), installed; "Learned Dodge Roll." and the bonus boosters tutorial;
- 28,250: back in the field, a save point appears on the platform; 28,900 the save points tutorial;
  29,100 a door rises at the platform's edge ("What's that strange door?");
- 29,600-30,300: the save menu (Save, Main Menu, Title Screen), slot 1 "Create new save data?",
  Yes, "Save complete." (slot 1: Station of Awakening, LV 2, play time);
- 31,000-31,300: at the door, Examine: "Now, open the door. Hold out the Keyblade." The Keyblade's
  light opens it;
- 31,800: the Destiny Islands title card; 32,400-34,600 the beach by the treehouse: Sora's lines with
  the voice ("Huh? How'd I get back home?" ... "These blocks!"), red-black bug blocks;
- 34,800: the Destiny Islands field: "The map" tutorial, then the field HUD with the island's map
  on the bottom screen and "Go talk to everybody!"; Selphie's event follows.

`continue_awakening.txt` with that save: the title (CONTINUE preselected), the Load screen with slot 1
(Station of Awakening, LV 2: the digest checks), "Load the data in Slot 1?" Yes, the save point with
the door ahead (~2,350), the door, the Destiny Islands card (~3,600), the same lines and the field
(~6,500), then Selphie's event: the same place as the first run. No boss in the Station of Awakening
in this game (the Shadows' battle was its fight); touch was not needed (the menus all take buttons).

| # | Stop | Where | Fix |
|---|---|---|---|
| 81 | call to NULL in `UpdateSubOverlayHandlers_020bb148` (START, the main menu) | ov039's sub-screen tables (overlay id, descriptor) name each descriptor in the first overlay dsd found at its address (ov036, ov034, ov085, ov086, ov095); the entry loads ov074-ov103, whose descriptor is there | patches `ov039/Data_ov039_020be930.patch`, `Data_ov039_020be8d0.patch` (wrong-overlay data) |
| 82 | stub `func_02021c94` (qsort, no US C unit) | the status menu's records | gap fill from the EU MSL source (`port/gapfill.json`) |
| 83 | fault at 0x62 in `StartCurrentAreaEvents_020bc55c` | ov073 calls 0x020bc55c by ov040's name; the relocation names ov039 (`LoadSlotSubBgImage_020bc55c`) | link: a bound name another overlay defines yields to the call site's relocation (13 references) |
| 84 | fault at 0x14 in `SetEntrySlotsVisible` | ov073 names `func_ov034_020bde84` (ov034: an FS routine); ov039's `InitScrollListWidgets_020bde84` is meant, and ov034 lies over ov073's own range, so it is never loaded with it | link: never bind to an overlay whose range overlaps the caller's (about 20 references) |
| 85 | fault at 0x34 in `ResolveWidgetPositionComponents` (the Stat Matrix's chip list) | ov075 calls 0x020bdf10, which ov034 and ov039 both hold; the relocation names both and both can be loaded beside ov075 | link: such calls go through a thunk that calls the overlay loaded most recently (`khr_overlay_pick`, 41 thunks) |
| 86 | two runs of one script differed from the first battle on | `InitRandomFromEntropy_02029ad8` folds the entropy words into `seed32`/`seed64`, which are never initialised: natively stack words that hold host addresses, so the seed changed with ASLR (`setarch -R` made runs agree) | patch: both start at 0 (`arm9/InitRandomFromEntropy_02029ad8.patch`) |
| 87 | the Stat Matrix updated once every six VBlanks (its camera crawled; a pressed A seemed lost) | the fast clock took every second read of the VBlank counter (`func_01ff80d4`) with nothing changed for a spin and jumped to the next VBlank; the matrix reads it about six times a frame | a spin is now 256 reads with nothing changed (`khr_irq.c`) |
| 88 | stub `func_0200ded0` (save: `BeginSaveSlotWrite`) | the SHA-1 block routine (original assembly) the save slot's digest is made with | HAL C (`port/hal/math_sha1.c`) |

Debugging note: output through `tools/container.sh run` (distrobox) loses lines under a heavy stream
(a trace printing thousands of lines a second dropped most of a run's log); redirect stderr to a file
inside the container (`tools/container.sh run bash -c "... 2> build/run/log.txt"`).

## 2026-12-20: the first battle (branch abi-battle, decomp us-abi 8e842b87d)

Run: `KHR_HEADLESS=1 KHR_SAVE=build/run/t.sav KHR_INPUT=@tools/input/first_battle.txt KHR_DUMP_FRAME=N build/linux/khrevita <rom>`.
The decomp moved to the fork's `us-abi` branch, which fixes the US register pass-through sites in the
C; the 46 port patches for such sites are gone (each checked against the new C first). The field
walk, the events and the battle field at 21,080 give the same frames as before (frames 9,300-9,800
of `field_walk.txt`, 9,600-21,080 of `first_battle.txt`: identical dumps).

**The first battle is played and won.** Dumps from `first_battle.txt` (top screen; bottom: HUD):
- 21,120-21,480: Sora and three Shadows on the stained-glass floor; the voice ("You've gained the
  power to fight." ... "Keep your light burning strong."), the "Attack" command and "HP gauge"
  tutorial windows; the battle HUD (COMMANDS: Attack, Sora's portrait and HP gauge, "Shadow" as the
  target's name);
- 21,500-21,900: Sora stands still; the Shadows sink into the floor, close in and hit him twice (the
  HP gauge loses about 7% at ~21,600 and again at ~21,880);
- 21,900-22,300: Keyblade combos, hit sparks, Shadows defeated with green HP orbs that restore the
  gauge (full again by 22,300); "All right! You've got it." at 22,000;
- 22,400: the "Prizes" tutorial; then more waves of Shadows, the "Command deck" tutorial (Quick Blitz,
  Sliding Dash above Attack), the stat matrix panel on the bottom screen (Medic, Magic Upgrade,
  Attack Upgrade, Blade Rush MAX), the clock level and its Finish command (Blade Rush at ~25,600);
- ~25,800: the last Shadow; a level up, then (~26,400) "Try it now. Open the main menu and install
  the Level Up chip you received in the Stat Matrix", and the bottom screen asks for it (26,600).
  The script stops there (the main menu is next).

| # | Stop | Where | Fix |
|---|---|---|---|
| 76 | fault at 0 in `FloorDiv_02021b08` (boot, mktime) | the fork's portable block in `func_02022674` declares `FloorDiv_02021b08` as returning `int`; it returns `div_t` (8 bytes), so the callee stored through the first argument | patch `arm9/func_02022674.patch` (struct-return, with the caller-pop attribute) |
| 75 | fault at 0xb in `func_02036828` (21,097): actor slots 5 and 6 empty | `FindStageObjectByOwner_020995c4` loops over `records[1]`, a one-element array in the middle of the stage manager structure; GCC takes index > 0 as undefined and compiled the loop for record 0 only, so the Shadows' stage group found no stage object (record 17 here) and spawned nothing | `-fno-aggressive-loop-optimizations` for the game units |
| 77 | stub `func_0200d58c` (CLZ, original assembly) | the effect slot allocator, when a Shadow drops orbs | HAL C (`port/hal/os_cpu.c`) |
| 78 | call to 0x00098029 in `UpdateActorController_020980fc` | the stage actor controller's state table (`data_ov001_020a02f8`) has no data unit: a ROM-filled stub holding DS addresses, split by a bogus DS symbol at 0x020a0303 | the link writes host addresses for relocations inside data stubs and merges a stub split mid-word (`khr_data_relocs`) |
| 79 | fault reading "pqrs" in `Obj_Construct` (~23,700) | the panel mode table `data_ov001_0209ef24[2]` names ov022's movie data at 0x020b7728; mode 2 loads ov025, whose object descriptor is there | patch (wrong-overlay data unit) |
| 80 | fault in `ShowSessionNameEntry_020639ac` (~23,860) | `UpdateFieldBgm` wrote the music state over the name table pointer: GCC packed `u8 pad[]` after `u32 a : 7; u32 b : 1;` into the bit-fields' word (bgm at 0x27f6, the DS has 0x27f8) | redirect rule: a zero-width bit-field after each run an ordinary member follows (556 units) |

## 2026-12-20: the Station of Awakening's events to the first battle (branch event-combat, decomp 2600b3c70)

Run: `KHR_HEADLESS=1 KHR_SAVE=build/run/t.sav KHR_INPUT=@tools/input/first_battle.txt KHR_DUMP_FRAME=N build/linux/khrevita <rom>`
(`tools/input/first_battle.txt`: a new game through the platform's events, the choices answered
Yes, to the battle field). New switch: `KHR_TRACE_SCRIPT=1` prints every script command run
(`docs/port/input_scripts.md`).

**Stop 69's cause: a field object got another object's model.** The objects the centre event
animates (groups 1 and 2 of the map's objects, the pedestals and the floating weapons) are
activated by `FieldObject_Activate`, whose `onActivate` acquires the object's two files through
`AcquireEffectRecordPair` -> `func_ov001_0207f0b8(resource, &record, 3)` and `func_ov001_0207f0a8`.
On the DS those leave `resource` in r0 for `ObjectManager_GetFirstEntryParam(index)` /
`GetSecondEntryParam` (the packed id of entry `paramTable[index]` of `/mo/mo`); the decomp declares
both `f()` and calls them with no argument, so natively the index was a stack word and every object
loaded `/mo/mo` entry 91 (a model with one animation per layer) instead of entries 101-114 (its
own, with two). The script's motion 1 then indexed past the one-entry set. With the index passed
(two patches) the objects load their own pairs and the event runs to its end (the voice's first line)
and the three pedestals can be visited.

Dumps from `first_battle.txt` (top screen; bottom: the field HUD and radar):
- 9,600: the centre event, a red emblem over the sky and the voice's first line;
- 11,140: at the sword's pedestal, Sora holding the sword, the question with a Yes/No
  window (No preselected: the script moves to Yes);
- 12,500: at the shield's pedestal, the give-up question (Yes/No);
- 13,110: the confirmation question (Yes and a second answer preselected);
- 15,000: the Disney Castle scene (Mickey, Donald, Goofy, Chip and Dale at Jiminy's journal, speech
  balloons), bottom screen off;
- ~18,500-20,000: back in the Station of Awakening on a new platform, a rainbow stair of bug blocks;
  climbing it starts the battle cutscene: Sora with three Shadows on a pink-and-white stained-glass
  floor, speech balloons, the Keyblade appearing (20,900);
- 21,050: fade to black; the battle field loads at 21,080.

| # | Stop | Where | Fix |
|---|---|---|---|
| 69 | hang in `NNS_G3dDraw` (animation object attached twice) | the centre event | above: `func_ov001_0207f0b8`, `func_ov001_0207f0a8` patched (register pass-through) |
| - | twenty more no-argument calls patched where the original leaves arguments in r0/r1 | ov001, ov016, ov021 | found by a scan (`docs/tech_debt.md`) |
| 70 | fault at 0xe0 in `func_0202eaf4` when the field shuts down after the form choice | `func_ov001_0207ef78` calls ReleaseResourceAndDetach with no argument (the resource it tests) | patch; and five other frees that drop the pointer they test |
| 71 | fault at 0x04000018 | `PlaceTextWindowFrame` (Disney Castle's text windows) passes `REG_BG2OFS_ADDR`, a define, to an inline store | redirect: a define naming an I/O register address passed to a call |
| 72 | the object heap ran out when the field restarted after Disney Castle (`Obj_Construct` on NULL) | `func_ov001_02063c54` destroys the handle it tests through func_0202a638 with no argument: a stale stack word destroyed again, a double free that broke the heap's lists (found with a free check: a block freed with signature `FR`) | patch (and `func_ov001_0206fbec`'s two) |
| 73 | (no fault yet) the stage show command's key | `func_ov001_020688d4` calls LookupPairValue with no argument | patch |
| 74 | fault reading +0x30 of a small number | `func_ov001_0207b3e4`/`0207b408` call the panel readiness check with no argument | patch |
| 75 | fault at 0x0000000b in `func_02036828` (frame ~21,097) | the battle field's first event (EV_W01 entry 7, opened by the field script at once) shows actor slots 6 and 5 (`func_ov001_02065388`: decrement a hidden count in the slot's actor); nothing registered slots 5 and 6 on this field | fixed on branch abi-battle (see the newer section) |

**Stop 75 (fixed later: the stage object lookup's loop, see the newer section).** At 21,080 the field script switches to the battle field: it loads object set
0, places the spawn, queues event pairs 0-10 -> events 5-15, activates objects 9 and 16 (actor slots
3 and 4), defines field tasks 0xb-0x11, 0x3c, 0x3d (disabled), and at 21,093 opens event index 2
(event 7). Event 7 begins with `func_ov001_02065388(6, 0, 1)` and `(5, 0, 1)`; the actor table has
only slots 0, 3 and 4 (Sora and the two objects). On the DS address 0xb is outside every
protection region, so these slots must exist there. No stage actors (`CreateStageActor`) and no
field units (`DispatchOverlayLoadByKind`) were created anywhere in the run, and no script command
was skipped for a missing table: what fills slots 5 and 6 (two of the three Shadows, most likely) is
the next thing to find. Skipping the two slots by hand (a diagnostic build, not committed) shows the
rest: event 7's three messages, then the battle field proper with the battle HUD (COMMANDS:
Attack, Sora's portrait and HP gauge), Sora running and swinging the Keyblade with A, and no
enemies. Combat (hits, damage) is not reached.

## 2026-12-20: the first field drawn right, walking (branch field-fix, decomp 2600b3c70)

Run: `KHR_HEADLESS=1 KHR_SAVE=build/run/t.sav KHR_INPUT=@tools/input/field_walk.txt KHR_DUMP_FRAME=9300 build/linux/khrevita <rom>`
(`tools/input/field_walk.txt`: the first field, then 600 frames of walking around the platform).
New debugging switches (`docs/port/input_scripts.md`): `KHR_TRACE_GX=N` (every command of 3D list
N), `KHR_TRACE_GX_BT=cc` (with a backtrace for command cc), `KHR_DUMP_POLYS=1` and
`KHR_DUMP_STATE=1` (the list shown and the registers/palettes/OAM/VRAM beside a dumped frame).

**The Station of Awakening looks right.** Top screen: the stained-glass platform (the yellow and
green Snow White window with its roundels) under the dark cloudy sky, Sora standing on it in the
middle distance with his shadow, small red, white and blue objects at the platform's centre; no 2D
layer over it. Bottom screen as before (location bar, radar, information panel). GL and the
software reference agree but for rounding (frame 14,900: 1,052 pixels differ by more than 4
steps, at polygon edges). **Walking works:** with `field_walk.txt` Sora runs down, left, right and
up across the platform from frame 9,000 to 9,600 (run animation, the camera following and turning,
the radar marker moving round the circle) and the game runs on to 9,800 and beyond.

What was wrong (none of it in the renderer):

| What | Cause | Fix |
|---|---|---|
| A grey striped surface filled the 3D view; Sora was a fan of huge polygons | NNS G3D's envelope (NODEMIX) and current-matrix (`NNS_G3dGetCurrentMtx`) code stores through MTX_MODE's word plus an offset. (a) The GX hook did not count a word handed out again as a fresh hand-out, so a store beside it (IDENTITY in mode 0) was delivered late, in mode 1; (b) the redirect pass mapped `(0x04000000 + 0x440)` as the I/O block's base plus 0x440, a plain store the hook never saw (delivered later in address order). Either way the projection was not identity while the skinning matrices were read, and the matrix stack held garbage and zero slots | `render/khr_gx.c`: a re-handed word is fresh again; `tools/gen/redirect.py`: a constant offset after a base inside the cast is mapped with it (`KHR_HW(0x04000000 + 0x440)`) |
| Vertical stripes every 4 pixels over the 3D, garbled tiles in the middle (engine A BG2/BG3) | No VRAM bank mapping: engine A's BG range still held the opening movie's frames (16-bit 0x8000 fill read as 4-bit tiles) and older tiles, where on the DS bank E brings its own contents | VRAM banks keep their contents (`runtime/khr_vram.c`, `docs/port/memory.md`) |
| Sora's arms and upper body flew off when he turned (walking) | `func_ov001_02089584` calls MTX_Identity33 on the caller's matrix through r0; the decomp's call has no argument, so the rotations were concatenated onto stack garbage | patch (register pass-through) |
| The title screen's top stayed white after the GX fixes (only by chance before) | `func_ov000_02061b88` passes the brightness on to SetBrightnessAndSyncMain through r0; declared and called with no argument | patch (register pass-through) |

**Current stop (69, narrowed): the centre event hangs.** Walking to the platform's centre (UP from
the start, as the old stop 69 did) starts an event: the camera swings round, Sora looks up. About
300 frames in, the event script (`ScriptCmd_PlayActorMotionOrBlend`, operands actor 7, layer 2,
motion 1; just before, actor 4, layer 0, motion 1) asks two field objects (from groups 1 and 2 of
the map's objects, three each) for motion 1 on a layer whose animation set has one entry (BMA0
and BTA0 here, `numEntry` 1 in the files loaded). `selectJointAnimationBlend` indexes past the
layer's array into the next layer's, gets the SRT animation already attached and attaches it
again: NNS's insert makes it its own `next`, and `updateHintVec` (and the other list walkers in
`NNS_G3dDraw`) loop for ever. The code is matched and the request is in the script, so on the DS
either these objects' animation sets have two entries (a different archive loaded for them, the
likeliest: a file choice that goes wrong natively) or the object is not drawn before the binding
is undone. Next: find which ROM file the objects' archive is (`KHR_TRACE_FILES`) and whether a
variant with two entries exists, and who loads it.

| # | Stop | Where | Fix |
|---|---|---|---|
| 69 | hang in `NNS_G3dDraw` | the centre event: an animation object attached twice (list cycle) | open (narrowed, above) |

## 2026-12-20: into the first field (branch field, decomp 2600b3c70)

Run (headless, fast clock, about 4 s to the field):
`KHR_HEADLESS=1 KHR_SAVE=build/run/t.sav KHR_INPUT=@tools/input/newgame_to_field.txt KHR_DUMP_FRAME=14900 build/linux/khrevita <rom>`
(`docs/port/input_scripts.md`: the fast clock, the script format, `KHR_WATCH`).

**Furthest point: the first field.** After the Disney Castle movies (frames ~2,800-7,300,
skipped with START) the opening scene runs in the field engine (3D, from ~7,500, with a
dialogue window ~8,000, advanced with A) and the field proper follows (~8,500 on): the
bottom screen shows the field HUD (location bar, the radar with the player's marker and
heading, the information panel), the top screen the 3D view with the party HUD row over
it. The 3D is drawn but does not look right yet: the view is filled by a large striped
surface with other geometry at the right edge and the HUD row's tiles are garbled (the GL
and software renderers agree within 443 pixels, so it is the geometry, camera or
textures, not the renderer). `KHR_RENDER3D=check` passes.

**Current stop (69): walking.** Holding UP in the field runs a few frames (collision and
the camera follow work after stops 67-68) and then hangs in `NNS_G3dDraw`
(`updateHintVec` <- the scene draw, `SceneNode_Draw` <- `func_02019188`); the watchdog
shows the loop. Not looked into yet: likely another layout or data stub in the model's
render commands. Combat was not reached.

| # | Stop | Where | Fix |
|---|---|---|---|
| 48 | fault reading `entries[-1]`: the command list is empty (no starter deck yet: right at this point), and `(0 + 0 - 1) % 0` gave -1 | `DrawFieldEntryRow` <- `InitFieldMenu` | the DS runtime divides by zero as quotient = dividend, remainder 0 (`_s32_div_f`/`_u32_div_f` return at once; the port had it backwards): `msl_rt.c`, `div_fixup.c` |
| 49 | stack off by 4 | `LoadOverlayInfo` (`MakeTypeTagPair` defined `void f(T *out, ...)`, called as returning a struct) | every function declared or defined to return a struct gets `callee_pop_aggregate_return(0)` (redirect pass), so both forms are mwcc's convention |
| 50 | write to a DS address | `InitOverlayFromPair` (a panel loads ov026 by hand) | port overrides for `InitOverlayFromPair`, `LoadAndVerifyOverlay`, `StartOverlay` (`khr_overlay.c`) |
| 51 | fault 0x020d2c20 (`(*(Actor **)34417696)`, a decimal address) | `func_ov053_020d2b20` | the redirect pass takes decimal literals after a pointer cast |
| 52 | NULL in `Actor_TakeHit` | ov053-057 actor factories call `func_ov059_...` | patches: the routines of the overlays loaded with them (own overlay, ov052) |
| 53 | `CpuClear16` to 0x1c4d (field manager's tile table overwritten) | `InitMessageLoaders` given no set | patch `func_ov001_0206c9c0` (register pass-through) |
| 54 | NULL `modeCallback` (+0x10ec read at +0x10f0) | the party actor (`u64 stateFlags` at 0x9ac) | no `-malign-double`: mwcc (ATPCS) aligns 64-bit members to 4, as i386 does |
| 55 | stub `MIi_UncompressBackward` | `StartOverlay` | port override (see 50) |
| 56 | NULL camera manager | ov047 bound `g_cameraManager_020c34e0` to ov036's ambiguous data | link: among overlays sharing an address, a definite symbol beats one dsd marks ambiguous |
| 57 | garbage index | `func_ov001_0206dc4c` | patch (register pass-through) |
| 58 | return into the heap (stack off by 4) | `RotateVecTowardVec` calling struct-returning helpers as `void f(T *out, ...)` | the aggregate-return rule (49) |
| 59 | field manager freed while in use | `func_ov001_0207f1e8` frees with no argument | patch (register pass-through) |
| 60 | garbage pointer | `func_ov028_020ba758` (an index passed through r0 to three calls) | patch (register pass-through) |
| 61 | call through NULL | NNS G3D texture matrix builders (`data_01ffae38`, an ITCM table stub) | filled with the native functions at start-up (`khr_codetables.c`) |
| 62 | NULL+0x48 | `func_ov001_0207abdc` -> `StepSubScreenFade` | patch (register pass-through) |
| 63 | NULL object destroyed | `func_ov001_0207a944` | patch (register pass-through) |
| 64 | ov000 (not loaded) called from ov001 | `func_ov000_02062c64` bound by its name; the binding is Thumb, ov000's routine ARM | link: the instruction set of the bound address decides between overlays |
| 65 | fault 0x04001050 | `set_engine_alpha_blend` passes a register address as an integer | redirect: register addresses as call arguments |
| 66 | fault 0x0400000e | NNS G2D's BGnCNT address table (`data_020530d4`, plain `u32`s) | redirect: register addresses in initialiser lists |
| - | **first field** (~frame 8,500) | | |
| 67 | call into ov095's data (walking) | collision filter `Camera_CanTrackTarget_020c1ba8` (ARM, taken not called) bound as data | link: a bound name that a unit defines at that address goes to that unit |
| 68 | fault 0x020c34e0 | ov047 leaf unit holds ov046's camera manager address as a `u32` | redirect: another overlay's data at an address only it defines for sure |
| 69 | hang in `NNS_G3dDraw` (walking) | `updateHintVec` | see the newer section |

## 2026-12-20: the opening movies and New Game into the field (branch movie-newgame, decomp 2600b3c70)

Run as before. Headless, a new game from the title with the opening movie skipped:
`KHR_HEADLESS=1 KHR_DUMP_FRAME=2400,6600 KHR_INPUT="1700-1705:A;2200-2205:START" build/linux/khrevita <rom>`
(add START presses to skip later movies; playback and the field run in real time, so a run
to the field takes several minutes).

**The movies play, decoded natively.** A on the title loads ov003 and ov022 and plays the
opening movie (MobiClip "MODSN3", 256x160 on the top screen, with its subtitles): the
game's own player (the five `.cpp` units now compile with g++) calls the portable frame
decoder from khdays-decomp (`port/movie/`) where it called the ARM payload, with the
decoder's coefficient tables read from the ROM's ov022 image (`khr_romfill.c`), and
`MobiClip_BlitRows` in C. Frames are timed by the movie's OS alarm (timer 1 modelled on
the host clock, `khr_alarm.c`). START skips a movie as on the DS. Sound is decoded by the
game, not played.

**New Game.** After the opening movie the game loads ov001 (the field session) and runs
its script: the Disney Castle scenes are movies (Jiminy's journal, Mickey and Jiminy in
the study, Sora), played the same way, and the session goes on to switch field mode
(ov021, ov028, ov016, ov027 loaded: the field manager, the HUD). 3D is drawn by the
render-3d pipeline merged from main.

**Furthest point / current stop (48):** the field mode switch after the Disney Castle
movies (the last dumped frame, ~6600, is the movie of Sora asleep). `InitFieldMenu` draws
the party gauge frames from a menu whose entry lists are empty (counts 0 in
`CycleMenuEntry`), so the entry it gets is the one before the array; on the DS that read
is junk but harmless, natively the junk label index faults. The real question is why the
lists are empty at this point (the new game's starting deck/party records, or a missed
initialisation earlier in the session); next step is to trace who fills `primaryCount`
(menu +0xd0).

| # | Stop | Where | Fix |
|---|---|---|---|
| 37 | stub `func_ov022_020a91a0` (createMovieStream, a `.cpp` unit) | `OpenMoviePlayback` | compile the ov022 `.cpp` units with g++ |
| 38 | jump into the decoder payload (zeroed data stub) | `DecodeMovieFrameIntoRing` | portable MobiClip decoder as the payload entry (`getCachedMovieDecoderCode` replaced); tables from the ROM; `MobiClip_BlitRows` in C |
| 39 | fault 0x04000106 (`(vu16 *)((u32)REG_TM0CNT_H_ADDR + id * 4)`) | `OSi_SetTimer` | macro behind an integer cast redirected; OS alarms on the host clock |
| 40 | stub `func_ov003_02064c10` (MeasureMovieSubtitleWidth) | subtitles | gap fill from EU |
| 41 | hang: the movie loop spins on the VBlank counter | `MovieScene_Run` | the counter read (`func_01ff80d4`) is a delivery point |
| - | **opening movie plays**; START skips it | | |
| 42 | NULL fault: stage manager read before the call that creates it | `CreateStageManagerTask` | patch (evaluation order) |
| 43 | NULL object: group index dropped | `func_ov001_0207f038` | patch (register pass-through) |
| 44 | stack off by 4: `div_t` returned through a callee-popped hidden pointer | `func_02022674` (mktime) | patch (struct return) |
| 45 | jump into ov004's data: ov001's callback bound to ov004 at the same address | `ScriptVm_ResolveOperand` (from ov022) | link: a module-named or Thumb-address binding goes to that module's function |
| 46 | stub `func_ov022_020a8ce0` (ov022's MeasureMovieSubtitleWidth) | in-field movie captions | gap fill from EU; patch `func_ov022_020a8ed8` (register pass-through) |
| - | **field session: Disney Castle movies** | | |
| 47 | SIGFPE: division by zero (the DS's runtime returns 0) | `RedrawGaugeCells` (HUD) | x86 `div`/`idiv` traps are given the DS result (`div_fixup.c`) |
| 48 | fault reading a garbage entry: the party/command list is empty (`primaryCount` 0), `(0 + 0 - 1) % 0` gives -1 as the DS runtime does, and `entries[-1]` holds junk that the DS reads harmlessly | `DrawFieldEntryRow` <- `DrawPartyGaugeFrames` <- `InitFieldMenu` (field mode switch, ov001/ov027) | open |

## 2026-12-20: to the title screen and past it (branch title-screen, decomp 2600b3c70)

Run: `build/linux/khrevita <rom.nds>` opens a 512x768 window with both screens
(top above bottom). Headless: `KHR_HEADLESS=1 KHR_DUMP_FRAME=1300,1450
build/linux/khrevita <rom>` writes `build/frame_01300.ppm` and so on (256x384,
top screen first; `KHR_DUMP_DIR` to change the folder) and exits after the last.
`KHR_INPUT="1700-1705:A;..."` holds buttons over frame ranges (keys joined by
`+`: A B X Y L R START SELECT UP DOWN LEFT RIGHT). The save is `KHR_SAVE`, else
`$XDG_DATA_HOME/khrevita/recoded.sav`. New switch: `KHR_TRACE_PXI=1` (every
PXI message, reply and backup request). The watchdog and crash reports now list
where each waiting game thread is.

**The title screen shows.** From a blank save: the save is formatted behind the
"Initializing..." notice (frame ~100-300), the licence and logo screens
(Nintendo, Disney Interactive Studios / Square Enix, h.a.n.d. / MobiClip, the
copyright page) run, and from about frame 1300 the title is up: the Kingdom
Hearts logo over the heart and emblem pattern on the top screen, Sora, Donald,
Goofy, Mickey and friends with the "NEW GAME" item and the copyright line on the
bottom. 3D is not drawn: anything the title draws in 3D (the "Re:coded" part of
the logo, likely) is missing. A on the title fades it out, stops the title
stream, loads ov003 and ov022 and starts the opening movie.

**Furthest point / current stop: the opening movie's decoder (ov022).**

    khrevita: STUB reached: func_ov022_020a91a0 (module ov022, DS address 0x020a91a0)
    func_ov022_020a91a0 <- OpenMoviePlayback_020a8338 <- MovieScene_StartStream_02063e94
      <- func_ov003_02064764 <- ScriptVm_RunFrame_02025b18 <- MovieScene_Run_020643f0

The MobiClip player's routines with no C (the five `.cpp` units, not compiled
yet, and the original-assembly decode routines). Next: compile the `.cpp` units
(the container has g++ now), then either the decoder or a "movie skipped" path.

Stops on the way, in order (continuing the table below):

| # | Stop | Where | Fix |
|---|---|---|---|
| 24 | NULL archive (the packed file id's container pointer lost its top bits) | `LoadPanelBgGraphics` | packed ids unpacked against the host main arena (`khr_fileid.c`, overrides) |
| 25 | stub `func_ov104_020d1f18` (DS Protect `DetectEmulator`) | `InitSaveSystem` | DS Protect answered as a genuine card (`khr_dsprot.c`) |
| 26 | jump to 0x020099a5 (a Thumb card task's address as a number) | `func_02009a54` | function addresses (Thumb with bit 0) rewritten to the native functions |
| 27 | hang: PXI tag 11 (backup memory) unanswered | `CARDi_Request` | backup memory served from a save file (`khr_backup.c`) |
| 28 | hang: the IPC-receive IRQ never taken | card thread | every pending IRQ taken at a delivery point (VBlank starved bit 18) |
| 29 | stub `_u32_div_f` | `GrantStartingRecords` | CodeWarrior runtime helpers in C (`port/hal/msl_rt.c`) |
| 30 | fault 0x05000000 (`offset + 0x5000000`) | `GX_LoadBGPltt` via `ShowTitleNotice` | region bases in integer additions redirected |
| 31 | stub `func_arm9_02023ba4` (`_ll_div`, a second entry) | `MTX_OrthoW` | port code may define entries by their stub names |
| 32 | fault 0x00033c00 (texture LCDC block 0) | `GX_LoadTex` | alias chains written out (aliases of image data kept stale addresses), `GX_ResetBankForTex` returns its value, LCDC block addresses mapped (patches) |
| 33 | NULL fault, arguments dropped | `func_0202f4b8` -> `func_01ffb2d4` | patch: pass (animation, track) on |
| - | **title screen up** (frame ~1300) | | 2D engines and window (milestone 2) |
| 34 | fault: packed id 0xfff499d0 (a name on the host stack has bit 31 set) | `PackNamedRecordEntry` (after A) | game stacks below 0x80000000, game main on such a stack |
| 35 | wait: title state 7 waits for stream 1 to end | `TryEnterPanelState` | sound alarms fire on the host clock |
| 36 | fault in `Obj_Construct` (descriptor bound to ov002's function at that address) | `UpdateTitleOverlayLoad` | shared-address references bound by symbol kind |
| 37 | stub `func_ov022_020a91a0` | `OpenMoviePlayback` | see the newer section |

With a blank save two waits also needed fixes: each backup request waited a
VBlank (a halted CPU now wakes at once for a pending IRQ), and the format notice
waits on `OS_GetTick`, which now comes from the host clock (`khr_tick.c`).

## 2026-12-20: OS_Init to the title screen (branch boot-osinit)

Run: `build/linux/khrevita <rom.nds>` (or `KHR_ROM`). Debug switches:
`KHR_WATCHDOG=<s>` (report where it is after s seconds, for hangs),
`KHR_TRACE_THREADS=1|2`, `KHR_TRACE_IRQ=1`, `KHR_TRACE_CARD=1`,
`KHR_TRACE_OVERLAYS=1`.

**Furthest point: `InitTitleScreen` (title scene, overlay 0 loaded), in its
`LoadPanelBgGraphics`.** Boot runs `InitEngine` (OS_Init, GX, heaps, touch panel),
`InitializeArchiveBackend`, sound init, enters the main loop (`Obj_UpdateAll`),
schedules the title scene, loads ov000, reads and LZ-decompresses files from the
ROM on the card thread, with VBlank IRQs delivered and three game threads
(launcher, card task, idle) switching on host contexts.

**Current stop: NULL archive in `RelocateArchiveSections_0202d248`:**

    khrevita: signal 11 (Segmentation fault) at address 0x00000004
    RelocateArchiveSections_0202d248 <- func_0202d314 <- GetBgDataFromArchive_0202b554
      <- LoadPanelBgGraphics_020616dc <- InitTitleScreen_02063240 <- Obj_Construct_0202a4b0

`FileLoader_LoadAlloc` returned NULL for the panel BG archive: the open failed (by
name: FNT lookup or the language path from `Msg_BuildLangPath`) or the heap
allocation did. The last card reads before it were a compressed file at ROM
0x0ca97600 (0x3d8 bytes) read in full. Next: find which.

Stops on the way, in order (what, where, fix):

| # | Stop | Where | Fix |
|---|---|---|---|
| 1 | stub `OS_DisableInterrupts` | `PXI_InitFifo` | HAL C for the CPSR/interrupt routines (`port/hal/os_cpu.c`) |
| 2 | hang: IPCSYNC handshake with the ARM7 | `PXI_InitFifo` | patch `PXI_InitFifo_0200e1f4` (runtime's ARM7 is ready) |
| 3 | fault 0x02fffdc4 (`(u32 *)(i * 4 + 0x02fffdc4)`) | `SetTableAEntry` via `OS_InitArena` | redirect generator: bases added inside a cast |
| 4 | stub `func_02002088` (`OS_InitLock`, no US C) | `OS_Init` | gap fill from `eu/libs/nitro/os/calls/OS_InitLock.c` (`port/gapfill.json`) |
| 5 | fault 0x02fffc40 (`return 0x2fffc40U;`) | `func_02004a00` | bare shared-area/DTCM literals become `KHR_HW_U` |
| 6 | fault 0x027e0280 (launcher stack canary in DTCM) | `OS_InitThread` | DTCM/ITCM data placed in `khr_hw_dtcm`/`khr_hw_itcm` at DS offsets |
| 7 | hang: ARM7 PXI callback mask | `InitOsPxiChannel` | shared 0x02ffff8c: every tag ready |
| 8 | fault 0x02fffc30 (`data_02fffc30` absolute) | `CTRDGi_HasValidModuleInfo` | absolute aliases in modelled regions point at host storage; no GBA cartridge (0xffff) |
| 9 | stub `func_02009c4c` (`CARDi_ReadRomWithCPU`) | `CARD_Init` | runtime card reads from the ROM file (`khr_card.c`) |
| 10 | fault 0x02056f64 (`u32 value0 = 0x2056f64U;`) | `func_0200911c` | main-RAM literals equal to a data symbol become that global |
| 11 | hang: card chip-id transfer | `func_02009b38` (card thread) | patch: the runtime gives the chip id |
| 12 | hang: DMA busy bit | `StartWordDmaTransfer` (`GX_Init`) | DMA engine (`khr_dma.c`), patch `MIi_DmaSetParameters` to start it |
| 13 | fault 0x020d9c20 (main arena lo) | `InitializeHeapHead` | patch `OS_GetInitArenaLo/Hi`: host arenas (`khr_arena.c`) |
| 14 | fault writing through `vectorSlot & ~0x800000` | `OS_InitException` | patch out the mirror store |
| 15 | stub `GXi_NopClearFifo128_` | `G3X_Init` | HAL C for GX FIFO and MTX routines (`port/hal/gx_mtx.c`) |
| 16 | fault 0x01fffea0, then a jump into `khr_hw_itcm` | `func_01ffa1f4`, `InitVBlankInterrupt` | ITCM data and function addresses become their symbols |
| 17 | hang: PXI send fails (FIFO error bit from 0xc408) | sound init | PXI to the runtime's ARM7 services (`khr_pxi.c`), patches to send/receive |
| 18 | hang: touch panel reply | `TP_WaitBusy` | SPI-device replies (NVRAM, TP, PM, MIC) |
| 19 | fault in `PMi_InsertList` (struct across dsd symbols) | sound init | every module's data units in one image per module at DS offsets |
| 20 | jump to garbage | `FS_LoadOverlay` | overlay load = re-initialise the overlay's data image (`khr_overlay.c`) |
| 21 | hang: card DMA read never completes | `ReadFileSync` | reads always take the CPU path (`CARDi_IsDmaReadable` = 0) |
| 22 | stub `MI_ReadUncompLZ8` | `StartStreamUncompress` | HAL C translation of the streaming LZ77 decoder |
| 23 | fault 0x04001000 (`u32 value0 = 0x4001000U;`) | `func_0200672c` | leaf-unit register locals redirected |
| 24 | NULL archive | `LoadPanelBgGraphics` | see the newer section |

## 2026-12-20: first link (decomp 573efa6fd)

The host `main` installs the crash handler, calls `SDL_Init(SDL_INIT_TIMER)` and
calls the game's `main` (arm9 `main`, linked as `khr_game_main`). Nothing else is
set up: no overlay loading, no I/O model, no shared work area, no threads.

**First stop: a stub, in `OS_Init`.**

    khrevita: calling the game's main
    khrevita: STUB reached: func_02004938 (OS_DisableInterrupts) (module arm9, DS address 0x02004938)
    khr_stub_hit <- func_02004938 <- PXI_InitFifo_0200e1f4 <- OS_Init_020034d0
      <- InitEngine_02029b54 <- khr_game_main <- main

`OS_DisableInterrupts` is one of the 114 original-assembly NitroSDK routines
(it reads and sets the CPSR I bit); it needs HAL C.

**With `KHR_STUB_CONTINUE=1`** (stubs return 0) the next stop is the first fixed
DS address:

    khrevita: signal 11 (Segmentation fault) at address 0x02ffff88 (a fixed DS address: see docs/port/hwaddr.md)
    khrevita: pc 0x806076e = PXI_InitFifo_0200e1f4+0x2e

0x02ffff88 is in the shared work area (`shared` region in `docs/port/hwaddr.md`),
written by the ARM7 and the boot ROM on the DS.

What boot needs next, in order:
1. HAL C for the interrupt and CPU-state routines (`OS_DisableInterrupts`,
   `OS_RestoreInterrupts`, `OS_EnableInterrupts`, the rest of the 114 asm stubs
   as boot reaches them), from khdays-port `port/hal` where the code is shared.
2. A host shared work area and I/O register model, and the `shared`/`io`
   redirection from `docs/port/hwaddr.md`, so `PXI_InitFifo` and the rest of
   `OS_Init` can run.
