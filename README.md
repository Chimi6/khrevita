khReVita
========

Kingdom Hearts Re:coded, running natively on the PS Vita. 60 fps, widescreen, sharper 3D, no emulator. Battery Optimized.

I wanted to play Re:coded on my Vita. The normal answer is an emulator. The abnormal answer is to take the
[matching decompilation](https://github.com/kh-recoded-decomp/kh-recoded-decomp), compile the actual game for the
Vita and rewrite everything the DS hardware used to do. So here we are.

You bring your own copy of the game. There is no ROM, no art and no music in here, and I can't give you any.

What you get
------------

- 60 fps (the DS ran at 30). The game's speed is the same, it's just smooth now.
- Real widescreen, with the bottom screen as a small map you can move or hide.
- 3D at up to the Vita's full 960x544.
- Mods: models, textures, music, text. [How to use and make them](docs/mods.md), and [how well heavy ones run](#how-well-do-mods-run).
- Menus on one screen: the DS spread them over two, here each is one full 960x544 picture. [Prefer two?](#one-screen-menus)
- Widescreen fields with the commands and health out in the corners (or in the middle like the DS, your pick).
- Built-in cheats, all off until you want them: no damage, strong attacks, EXP x4, munny x10 and more. They're under Mods > Cheats.
- The 100-floor Avatar Sector, [no DS friends required](#the-avatar-menu-floors-without-streetpass).

The menu
--------

**Press Start + Select together** at any time. That's where the power modes, screen layout, minimap, sound, mods and the fps
counter live. The game pauses while it's open, and your choices are kept.

### One screen menus

The main menu, save and load, the matrices, the shop, config, the quests, Select a World, the rewards, the title,
the Avatar Menu, Tag Mode and the Avatar Sector's floors are laid out as one screen.
That's the default. If you like to see both DS screens, go to **Start + Select > Display > Game menus** and pick another:

- **One screen**: what you get out of the box.
- **Side by side**: both DS screens, the same size.
- **Big and small**: one large, the other small beside it.

You can also put **Game menus** on a hot key and flip through them while you play. Touch works in all of them, wherever the DS took it.
The Debug Reports, the Theater and a battle's report still show both screens side by side.

### Bigger HUD and text

Small letters on a small screen? **Start + Select > Display > HUD and text** makes the commands, health and minimap Large or Extra large,
and the speech bubbles Large. The sizes for the HUD need the Widescreen view with the HUD at the edges, which is what you get out of the box.

Speed vs battery
----------------

I had it working, and then I did a few more optimization runs anyway, to push the battery and CPU use down as far as I
could. This is where it landed:

| Mode | 3D | fps | Exploring | Nonstop fighting |
|---|---|---|---|---|
| Sharp Auto | 960x544 | 60 | ~6.9 h | ~5.4 h |
| **Auto** (default) | 676x384 | 60 | ~7.7 h | ~6.6 h |
| Battery Saver | 676x384 | 30 | ~8.6 h | ~7.6 h |

That's hours per charge on my Vita at about 75% brightness, worked out from the drain. Exploring is Traverse Town, fighting is
one Sora against 99 Shadows. All three hold their fps in both. They run the CPU at the Vita's normal 333 MHz and only go to 444 when a scene needs it. No overclocking plugin needed.

There's also **Max Performance**, which keeps everything at full speed all the time. The normal game doesn't need it. It's
there for heavy mods, and it eats the most battery (about 6.4 h exploring).

Install
-------

You need a Vita with HENkaku or Ensō, and VitaShell.

1. In HENkaku Settings, turn on **Enable Unsafe Homebrew**.
2. Get `libshacccg.suprx` into `ur0:data/`. If you run other homebrew ports you probably have it already. If not,
   [this guide](https://cimmerian.gitbook.io/vita-troubleshooting-guide/shader-compiler/extract-libshacccg.suprx) shows how.
3. Download `khrevita.vpk` from the [releases page](https://github.com/Chimi6/khrevita/releases) and install it with VitaShell.
4. Dump your own US copy of the game and put the `.nds` file in `ux0:data/khrevita/`. Any filename works, but it has to be
   the US version (`BK9E`).
5. Start khReVita. Press **Start + Select** in the game to set it up the way you like.

The first start takes about a minute longer, because your Vita is building its shaders. It happens once. It is what it is.

Controls
--------

| Vita | Does |
|---|---|
| Circle, Cross, Triangle, Square | A (attack, confirm), B (jump, back), X (use a command), Y, in the same spots as on the DS (you can change them) |
| D-pad or left stick | Move |
| L / R | Command shortcuts / camera behind Sora |
| Right stick | Hot keys, or the camera if you like; see below |
| Touch screen | The DS's touch screen |
| **Start + Select** | The khReVita menu |

### Hot keys

The game never used the right stick, so khReVita does. Flick it, or hold **Select** and flick it for four more:

| Flick | Right stick | Select + right stick |
|---|---|---|
| Up | Swap the two screens | **2x speed**, on and off |
| Down | Minimap on/off | FPS counter |
| Left | Full screen | Map or tree on the bottom screen |
| Right | Next view (widescreen, 4:3, 4:3 + side screen, stretch) | Next power mode |

Change any of them in **Start + Select > Controls > Hot keys**, where there's more to pick from: smooth or crisp picture, 60 fps interpolation, layout mode,
game menus layout and mute. Under **Controls > Buttons** you pick what each button does.

**The game shows your Vita's buttons.** Where it used to say A, B, X or Y, it now shows circle, cross, triangle or square, and if you change
what a button does, the pictures follow. Miss the DS letters? Set **Controls > Button icons** to DS.

**Circle or Cross to confirm: your pick.** **Controls > Confirm button** has two choices, and they're only names for the button style. Either works on any Vita:

| Confirm button | Attack / confirm | Jump / go back |
|---|---|---|
| **Japanese** (the default) | Circle | Cross |
| **Western** | Cross | Circle |

Japanese is where the DS had its A and B, so it's the default. The khReVita menu itself goes by your Vita, and always shows which button
selects. Did you swap Circle and Cross in the Vita's own settings (**Accessibility > Button Assignment**)? khReVita sees that when it starts, and
goes by the button you really press. You start on Western then, so your controls stay the way they were.

**Want the camera on the right stick?** Set **Controls > Right stick** to Camera. The hot keys then all need **Select** held: the ones from the stick
alone move to the D-pad.

**Photo mode** (under **Extras**, or put it on a hot key) freezes a field or a battle, hides the HUD and gives you a free camera on both sticks. Take
the picture with the Vita's own screenshot buttons.

**Hold R while people talk** to rush through the text. It stops at every question, so it never picks an answer for you.

**2x speed** is for grinding and for text you've read before. The sound speeds up too, cutscene movies don't, a small "2x" stays in
the corner while it's on, and it eats more battery. In my own playing so far the picture holds about 50 to 60 fps with it on; the
heaviest rooms don't quite reach double speed. You'll also find it under Extras.

Your save
---------

It's `ux0:data/khrevita/recoded.sav`. Each time you save over it, khReVita keeps the one from before, the last 8 of them. Saved
in the wrong spot? **Start + Select > Extras > Save backups**, pick one, and the game starts again from there. The save you had
is kept too, so you can change your mind. (They're ordinary save files in `recoded_backups`, if you want to copy them off the Vita.)

The Avatar Menu (floors without StreetPass)
-------------------------------------------

Nobody told me how this works either, so: it's a side mode built on StreetPass. You make a little avatar, collect other people's,
and every one you collect becomes a floor of a 100-floor dungeon.

1. **Tag Mode** collects avatars. They show up as letters tied to a balloon. Open them with the touch screen for a scratch card
   and a new floor.
2. **Avatar Sector** is where you fight through those floors. It stays gray until you have your first letter. Every 10th floor is
   a special challenge.
3. **Customize Avatar** is dress-up. The outfits come from clearing floors.

The catch: you needed other players walking past with a DS. If nobody's around, the original makes up a pretend avatar about every
40 minutes, so all 100 floors would take around 60 hours of waiting. No.

So khReVita speeds that up. Pick under **Start + Select > Extras > Avatar letters**:

| Setting | A new letter about every | Time in Tag Mode for all 100 floors |
|---|---|---|
| Original | 40 minutes | ~60 hours |
| **Faster** (default) | 5 minutes | ~7.5 hours |
| Fast | 1 minute | ~1.5 hours |

**Real people count too.** Two copies of khReVita on the same Wi-Fi find each other in Tag Mode, usually within half a minute, and swap
avatars the way two DS systems did. Only your avatar, its name and its message are sent, only on your own network, only while you're in
Tag Mode. Off switch: **Extras > Tag Mode Wi-Fi**. (On a PC, the firewall has to allow UDP port 27259.)

**Leave a note.** Your avatar carries a name and a short note of up to 26 letters to everybody it meets. On the DS both came from the
system settings. Here you type them under **Start + Select > Extras > Avatar name** and **Avatar note**, before you open the Avatar Menu.
Write a new one whenever you like: friends who already have your letter get it the next time you meet in Tag Mode, once a day at most.
It arrives on a balloon and goes into the letter they have. (Their game needs version 1.3.2 or later, and so does the server if you use one.)

**Friends far away count too**, if one of you hosts a Tag Mode server. That's the next part.

Host a Tag Mode server
----------------------

One person runs a small server at home, everybody drops their avatar card on it, and you all get each other's. It keeps everyone's last
card, so you don't have to be on at the same time. There's no official server: it's off until you set one up with friends.

**If you're hosting**, you need a computer that stays on:

1. Get **Python**, the free program that runs the server. You don't need to know anything about it. The current version is 3.15 (3.8 is the oldest that works).
   - **Windows:** get the Python install manager from [python.org/downloads](https://www.python.org/downloads/), then open Terminal and type `py install 3.15`.
   - **macOS:** get the installer from [the same page](https://www.python.org/downloads/) and click through it.
   - **Linux:** you probably have it. If not, install `python3` with your system's package manager.

   To check, type `py --version` on Windows or `python3 --version` anywhere else. Keep it updated for as long as you host.
2. Download `khrevita_tag_server.py` from the [releases page](https://github.com/Chimi6/khrevita/releases) (under **Assets**) and put it in a folder of
   its own.
3. On Windows, open the one port it needs: right-click the Start button, choose Terminal (Admin) and paste
   `New-NetFirewallRule -DisplayName "khReVita Tag Mode" -Direction Inbound -Action Allow -Protocol UDP -LocalPort 27260`.
   (Clicking **Allow** when Windows asks works too, but that opens every port to everything you run with Python.
   [How to undo either](docs/tag_server.md#windows-firewall).)
4. Start it: on Windows, double-click it. Anywhere else, open a terminal in that folder and type `python3 khrevita_tag_server.py`.
5. The window shows your **password** and what to set in your router: forward **UDP port 27260** to that computer. Only the host does this, once.
6. Give your friends your public IP address (search "what is my IP") and the password.

Leave the window open. It tells you who comes and goes, blocks strangers who try to guess the password, and takes orders: type `help`.

**If you're joining**, or playing on your own server, go to **Start + Select > Extras > Tag Mode online**:

1. **Server**: the address you were given. You only need to add a port if the host changed it, like `203.0.113.7:27261`. In the same
   house as the server? Use the computer's local address, like `192.168.1.20`.
2. **Password**: the one you were given.
3. **Online**: On. Then go to Tag Mode, and the first balloon usually shows up within half a minute.

Only do this with people you know. Your friends learn your home's IP address, and you can see theirs and read every card.
[The full guide](docs/tag_server.md) has the rest: what the error messages mean, blocking someone, running it in a container, and what to do
if your internet provider won't let you forward a port.

Seeing flickers?
----------------

The game itself draws 30 pictures a second. To get to 60, khReVita works out an extra one between every two, and if something
flickers, tears or flashes, that's almost always the part to blame.

- **Quick fix:** Start + Select > Performance > turn off **60 fps interpolation**. The flickers should be gone. You're back to
  30 fps, same as the DS.
- **Please [tell me](https://github.com/Chimi6/khrevita/issues) where it happened.** A screenshot (PS + Start) helps a lot. I'm
  playing through the whole game myself and fixing the ones I find as I go, and I'll fix yours too.
- **Running heavy mods?** High-poly models and the like cost extra for every picture drawn. If the game starts to slow down, try
  **Max Performance** first. When a scene is still too much for 60, khReVita drops to an even 30 by itself and goes back up when it can.
  If you notice it switching a lot, turn interpolation off and it stays at 30.

A few flashes are supposed to be there. The game is about corrupted data, and that misty red square on Destiny Islands is the
original's.

How well do mods run?
---------------------

I tested two heavy ones on a real Vita, in widescreen with 60 fps interpolation on:

| Mod | Where | 1.0 | 1.1 | 1.2 |
|---|---|---|---|---|
| **Models:** *High Poly Models* by **SonicNerdLOL**, much more detailed models for Sora and the Kingdom Key | Castle Oblivion, a room full of enemies | about 37 to 49 fps* | 56 fps, down to 50 | **59.6 fps**, down to 58 |
| | Destiny Islands, the beach | about 60 fps* | 60 fps | 60 fps |
| **Textures:** my own test pack, 72 large textures in one room | Castle Oblivion, the same room | only 34 of the 72 textures fit | 59 to 60 fps | **59 to 60 fps** |

\* An estimate, from a test version made the night before 1.0.

That's at the Vita's 444 MHz for the CPU and 222 MHz for the GPU, with up to a minute of play in each place. The first visit to a room prepares
a pack's textures, so they take a while to appear that one time. Neither mod is part of khReVita. [How to use and make mods](docs/mods.md).

Does it actually work?
----------------------

The story runs from New Game to the credits on a real Vita. I've played Destiny Islands and Traverse Town by hand. The rest was test
scripts, some of them cheating, so a normal play-through can still find something they didn't. If it does,
[open an issue](https://github.com/Chimi6/khrevita/issues) with what you were doing and `ux0:data/khrevita/log.txt`.

Building it yourself
--------------------

You need `git` and `podman` (or Docker). Then:

    git clone --recurse-submodules https://github.com/Chimi6/khrevita.git
    cd khrevita
    tools/vita.sh build

The first time it also downloads the Vita tools (about 1.5 GB), so give it a while. The package ends up in `build/vita/khrevita.vpk`.

**On Windows,** use WSL, the Linux that comes with Windows 10 and 11:

1. Open PowerShell as administrator, run `wsl --install -d Ubuntu`, restart, and open **Ubuntu** from the Start menu.
2. In there, run `sudo apt update && sudo apt install -y git podman`.
3. Run the three commands above in the same window. Stay in your Ubuntu home folder: it's much faster than `/mnt/c`.
4. `explorer.exe build/vita` opens the folder with your package in Windows.

There's a 32-bit Linux build for development too. Start with [docs/port/build.md](docs/port/build.md) and [docs/port/vita.md](docs/port/vita.md); the rest of `docs/port/`
is every rabbit hole I fell into on the way.

Thanks
------

The [Re:coded decompilation](https://github.com/kh-recoded-decomp/kh-recoded-decomp) team, without whom none of this exists, and
[khdays-port](https://github.com/Yokimitsuro/khdays-port), which did this for 358/2 Days and whose graphics and sound code this builds on.
Details in [THIRD_PARTY.md](THIRD_PARTY.md). My code is MIT.

Kingdom Hearts belongs to Square Enix and Disney. This is a fan project and isn't connected to either of them :)
