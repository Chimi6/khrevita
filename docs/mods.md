# Mods

A mod is a folder with a few files in it that the game uses in place of its own: a texture, a line of text, a tune, any
of the game's files. Nothing is rebuilt and your ROM is never changed. Take the folder away and the game is as it was.

## Putting mods in

Each mod is **one folder** inside the `mods` folder:

- PS Vita: `ux0:data/khrevita/mods/` (the app makes it the first time it starts). Copy with VitaShell or over USB.
- Linux: `mods/` beside the program, or any folder you name in the environment: `KHR_MODS=/path/to/mods`
  (`KHR_MODS=0`: no mods).

A mod you got as a `.zip` must be unpacked first, so that you have `mods/<the mod>/mod.ini`.

**Mods from [GameBanana](https://gamebanana.com/games/25058)** made with the Kingdom Hearts DS Project Editor (`.recoded` files) work too. A
`.recoded` file is a zip: rename it to `.zip` and unpack it into a folder of its own, so that you have `mods/<the mod>/mod.yml` and
`mods/<the mod>/root/`. Two mods that change the same thing (two looks for Sora) do not mix: tick one.

Open the settings menu (Start and Select together on the Vita, F2 on Linux), choose **Mods**, and tick the ones you
want. The line below the list says when the change counts:

| What the mod has | The change counts |
|---|---|
| 3D textures, music and sounds | now: as soon as you close the menu. Music starts again from its beginning |
| text, 2D pictures, one file of the game | from the next room, or the next event |
| several files of the game that belong together (a model and its movements) | from the next room if the game holds none of them, else after a restart |

What is on the screen stays as it is until the game loads it anew. When a change needs a restart, **Restart now**
appears at the end of the list. It asks first: progress since your last save is lost. You need not use it: the change
also counts the next time you start khReVita, and often earlier (the game loads everything anew when you go to another
world or into a system sector).

You may copy a new mod in while the game runs: open the Mods page and it is there, switched on. Do not change or delete
the files of a mod that is on while the game runs; switch it off and go to another room first. If there was no mod at all
when the game started, a new one that changes files, text or 2D pictures needs a restart.

If a mod seems to do nothing, look in the log (`ux0:data/khrevita/log.txt`; on Linux the terminal) for lines that begin
with `khrevita: mods:`. They name the mod, the file and what is wrong. A file that cannot be used is left out, and the
game's own is used.

**Only install files you trust to be what they say.** The game checks sizes and kinds, but a mod that replaces the
game's models, maps or scripts with nonsense of the right kind can still make the game stop. Your save file is not
something a mod can write to.

## Making a mod

You need Python 3.8 or newer, this repository's `tools` folder, and your own ROM.

### 1. See what there is

    python3 tools/mods.py dump --rom "your game.nds"

This writes a folder `dump` with everything a mod can replace, **under the names a mod uses**:

    dump/files/      every file of the game, unpacked
    dump/text/       the game's text, as lines you can edit
    dump/textures/   the 3D textures, as PNG
    dump/graphics/   the 2D pictures, as PNG
    dump/sounds.txt  the names of the music, effects and voices

It takes a few minutes and about 350 MB. `dump --kinds text,textures ...` writes only those kinds, and
`dump ... ui/menu ev/EV_W01` only files whose path begins so.

**The dump is the game's data. Never share it, not even changed a little:** a tinted texture is still the game's
picture. Share only what you made yourself.

### 2. Make the folder

    mods/My mod/
        mod.ini
        text/...  textures/...  graphics/...  sounds/...  files/...

Only the folders you need. `mod.ini` is a small text file:

    name = My mod
    author = Me
    version = 1.0
    description = One or two short sentences for the Mods page.
    order = 0

When two mods change the same thing, the one with the higher `order` wins; with the same `order`, the one whose folder
name comes later in the alphabet. (Of two mods that change different lines of the same text file, both count.)

A folder name may have up to 63 bytes and no `=`. Names that begin with a dot are passed over.

### 3. Change something

Copy a file from the dump to the same place in your mod, and edit the copy.

**Text** (`text/`). Open the `.txt` in any editor that saves UTF-8. Each line is `key = text`. Keep only the lines you
change:

    0 = Stat Board
    1 = Put stat chips on the board, or switch cheats on.

- `\n` begins a new line on the screen. `{1}`, `{3}{FF}` and the like are the game's own codes (colours, pages): keep them
  where they were. Characters such as ㌃ and ㍉ are pictures of buttons. For a real `{` write `\{`.
- A short text (up to 31 characters) may grow to 31. A longer one may be as long, and have as many lines, as the longest in its
  file, with at most 63 characters in a line. `check` says when a text does not fit. Look at it in the game: nothing wraps by itself.
- What is said in scenes is in `ev/`; menus in `ui/menu/str/en/`; items, commands and places in `db/en.p2`; the movies'
  subtitles in `mv/MV.p2`. The dump has English; `--all-languages` adds the others.

**Textures** (`textures/`). The numbers at the end of the name say which texture it is; the rest of the name and any
folders are for you: `crate-c5cb1284_06b650e9.png`, `town/wall-0e99ca06_a6a3ecfb.png`.

- The PNG may be the original's size, or exactly 2, 4 or 8 times that (at most 1024 a side). Larger ones are smoothed.
- The first number is the picture, the second its colours. Leave the second out (`crate-c5cb1284.png`) and the PNG is
  used whatever colours the game gives that texture.
- A few textures are not in the dump, because the game makes them while it runs or colours them in a way the dump does not
  know. On Linux, `KHR_TEX_DUMP=some/folder` writes every texture the game draws while you play, under its name.

**2D pictures** (`graphics/`). Menus, scene backgrounds, icons. They must stay the same size, and an **indexed** PNG
(256 colours); your paint program must not reorder the palette. You may change the palette's colours. Many are sheets
of small tiles that the game puts together, and look jumbled; the backgrounds in `ev/2D/bg.p2` are whole pictures.
There are no higher resolutions for these.

**Music and sounds** (`sounds/`). A WAV (8, 16 or 24 bits) or an Ogg Vorbis file, mono or stereo, at up to 96,000 Hz,
named after the sound in `sounds.txt`:

    sounds/seq/Ttown_F.ogg                     music
    sounds/seqarc/COMMON/se_cmn_click.wav      an effect
    sounds/strm/Title_BGM_PCM8.ogg             the title music, jingles, voices

- Loop points: a WAV's own (`smpl`), or the comments `LOOPSTART` and `LOOPLENGTH` (in samples) in an Ogg file. Music
  without them starts over at its end.
- The volume settings and the game's fades work on it. Make it about as loud as the game's other sounds.
- Use Ogg for long music: a WAV is ten times as large.

**Any other file** (`files/`): models, animations, maps, tables, fonts, movies, in the game's own formats, for tools
made for DS games. `files/ev/ch/01.z` stands for a whole file; `files/mi/wd/W03#4.nsbtx` for part number 4 of a
packed file (what follows the number is only for you and your editor). Files are written unpacked and need not be packed
again. They may be larger or smaller than the original, but at most 1 MiB larger, and a file of no known kind may not be
smaller. A replaced model must have the same bones for the game's animations to fit.

### 4. Check and share

    python3 tools/mods.py check "mods/My mod" --rom "your game.nds"
    python3 tools/mods.py pack  "mods/My mod" --rom "your game.nds"

`check` names each mistake it finds. `pack` does the same and, when there is none, makes `My mod.zip`.

## Examples

`examples/mods/` has four small mods, all drawn and written for this purpose. Copy them into your mods folder:

| Mod | What to look at |
|---|---|
| Example Text | command names in the field, the main menu, the question at a portal in Traverse Town |
| Example Texture | the grey blocks of the system sectors are wooden crates, at four times the resolution |
| Example Picture | the castle library behind Mickey and the others is a night landscape |
| Example Sound | a bell tune in Traverse Town, and another click |

## Limits

| | |
|---|---|
| Mods at once | 64 |
| 3D textures shown at once | 24 MiB on the Vita, 128 MiB on Linux. On the Vita a texture of 1024 x 1024 takes 0.7 MiB, one with see-through parts 1.4 (some colours cannot be packed so: 5.3). Past the limit the largest are shown at half their size |
| Sounds kept ready | up to 2 seconds long, 8 MiB together on the Vita; longer ones are read while they play |
| The game's memory | 4 MiB more than on the DS when any mod is installed |

Textures are read from the card when the game first draws them, so the original can show for a moment. On the Vita the first time takes longer (a
second or so for each large one, while you play on): the game makes a packed copy with smaller sizes for things far away, and keeps it in
`ux0:data/khrevita/textures` (at most 512 MiB; the oldest go first). You may delete that folder at any time while the game is closed.

`mod_textures` in `settings.txt` says how textures larger than the original are shown: `auto` (what suits the machine), `light` (packed, with smaller
sizes: what `auto` is on the Vita), `smooth` (all their colours, with smaller sizes: Linux) or `plain` (as the PNG is: the most work for the Vita, and far
things flicker as they move). It counts from the next start.

Models cannot be glTF or FBX, and mods cannot carry code.
