# Mods: how the port reads them

For players and makers: `docs/mods.md`. Code: `port/mods/` (our own; the folder layout and most names are khdays-port's),
`tools/mods.py` with `tools/modkit/`, tests `port/tests/mods_test.c` and `tools/tests/test_mods.py`.

## Start

`khr_card_open` calls `khr_mods_start` once. The folder is `$KHR_MODS` (`0` or empty: none), else the host's
(`khr_mods_folder`: `ux0:data/khrevita/mods`), else `mods` beside the program. It lists the folders, reads each `mod.ini`,
sorts by `order` then name, walks the folders of the mods that are on (`mod:<folder>=0` in `settings.txt` turns one off) and
sorts out what each file replaces. The folder is looked at again only when the menu's Mods page is opened. Links inside a mod are not followed, so nothing
outside its folder is read; no name inside a mod is ever used as a path.

With no mods installed, what is left is one test of a variable in `khr_card_read` (`khr_mods_rom`), in the 3D texture look-up
(`khr_mods_tex`, only when a texture is uploaded) and in each block of the mixer (`khr_mods_sound`).

## Switching

The Mods page switches a mod (`khr_mods_toggle`), closing the menu applies it (`khr_mods_apply`). `Mod`, `ModFile`, pictures
and sounds stay where they are in memory once found, since threads may be at work on them; only indexes are replaced.

- **Textures**: the game's thread makes a new index, the drawing side takes it at the start of a frame (`khr_mods_tex_changed`)
  and looks each texture up anew when it is next drawn. A picture whose mod is off is dropped by the decoder or the drawing
  side, whichever has it.
- **Sounds**: the mixing side takes the new index at its next look-up, under the driver's lock. The original runs on
  unheard beside a mod's sound, so it is heard at once when the mod goes off; a mod's file starts from its beginning.
- **Files**: a place past the card's end always means the same bytes. What a file is with another choice of mods gets a
  place of its own (a `Variant`, made once and used again), and the old places go on being answered. So a header, a size
  or an open file the game holds fits what it reads by it, whenever that is. Only the file table changes. The game reads it
  once, at its start, into its own memory: `commit` writes both, after checking that the game's copy is as we left it.

The table changes at two points (named patches): `AdvancePendingScene`, between two scenes, when the scene heap has just been
made anew and nothing loaded is left; and `EnterPendingRoom`, as the field session enters a room or an event. Files that belong
together must not be of two minds, so a mod with more than one replaced file (or a whole container) is a **set**: in a room it is
switched only when the game has read none of its files since the scene began (`touched`). Texts and 2D pictures keep
the original's form one by one, so they switch at any room. What the game read before its first scene it keeps for good
(`resident`; only `sd/sound_data.sdat`): that needs a restart. In the scripts a session has a new scene at each system sector and world.

The larger arena and script buffers are reserved when any mod is installed at the start, on or off: the memory is the
port's own in any case. Without one, a mod with files copied in later needs a restart.

Places last for 1.5 GiB of changed files. When half is used they are all taken back between two scenes; when they run out before
that, the change waits for the scene. "Restart now" is `khr_host_restart(-2)`: exec on Linux, `sceAppMgrLoadExec` on the Vita
(the parameter goes through `restart.txt`), which the game's own "Title Screen" uses too. The menu does not open while a save is
being written (`khr_backup_busy`), so neither quitting nor restarting can cut one short.

`KHR_MODS_SHAKE=<seed>[,<frames>]` switches mods at random at any VBlank; `KHR_TRACE_CARD` shows scenes and rooms between the reads.

## Files (`khr_mods_rom.c`)

The game finds everything by its place on the card: the file table gives a file's place, a packed container's header
("P2") its entries'. So nothing in the game's code changes:

- A replaced file gets a place past the card's end (0x20000000 up). The file table is answered with that place.
- A read there is put together from pieces: a mod's file (four stay open), a buffer, or a part of the card.
- A container with replaced entries is the card's own data with a header of ours, the new entries after the old data.
- An entry or `.z` file that is compressed on the card is given to the game as an LZ stream of plain bytes only (an eighth
  larger, no work); a mod's file that is a valid LZ stream already goes as it is.

Checks, each with the original as the way out: a known kind must begin as the original does; NITRO files must be as long
as their header says; containers must have a sound table and at least as many entries; a file of no known kind must not be
shorter than the original; at most 1 MiB larger once unpacked, but for containers, movies and the sound archive, which are
not loaded whole. With mods installed the main arena is 4 MiB larger (`khr_arena.c`), which the game's default heap takes.

What is not checked: the contents of models, maps and scripts past their headers.

## Text (`khr_mods_text.c`, `tools/modkit/text.py`)

Four formats, found out from the ROM and checked by reading every text file of it:

| Where | Format |
|---|---|
| `*.s.z`, `ui/btl/str_*.p2` | `u32 8, u32 count`, then per text `u32 size` (with itself) and UTF-16 with its 0 |
| `db/<language>.p2` | #0, #1: the descriptions' start, names, descriptions, each UTF-16 with its 0; #2, #7: 0x28 bytes, then texts; #3-#6: a table of u32 places, then texts |
| `ev/EV_W*.p2`, `ev/2D/EV_W*.p2` | a script: `u32` its code's end, commands (`u8` two of opcode, `u16` length in words), a pool. An operand of kind 0x40 names a table of seven places in the pool (ja en fr de it es -), UTF-8 |
| `mv/MV.p2`, `mi/mi/*` (inside "CAKP") | the same scripts; command 0x0103 with an operand of kind 2 shows a subtitle, one block of commands a language (0x0500 with the test "language is N") |

Edited texts go to the end of the pool or table and the one word that names them is changed; lists and rows are written
anew. The game copies texts, unchecked, into buffers of 32, 64 (also each line of a dialog) or 256 characters, so a text of up
to 31 characters may grow to 31, a longer one to its file's longest, with lines of at most 63 and no more of them than the
file has. A first rule by length alone crashed in a tutorial's dialog. All 11,290 English texts filled up to these limits: the 48
play-test scripts, each from its usual save, end as they should (texts run out of their boxes, nothing stops).

A script is read into a buffer of a fixed size (8 to 64 KiB, a session's from a table), unchecked when it is compressed. With mods installed
`func_020257c4` (`khr_arena.c`) makes each 16 KiB larger, and neither text nor a replaced script may add more than that.

## 3D textures (`khr_mods_tex.c`, `render/khr_gl3d.c`)

A texture is named by two CRC-32s: of its texels as they lie in VRAM (with format, size and the colour-0 bit first), and of the palette's
colours its texels use, in order. Neither its place nor unused colours count. They are worked out when a texture is
uploaded, only with texture mods. The PNG is read and decoded (stb_image) on a thread of its own with the lowest priority,
then sent to GL when the game's thread next prepares a list, at most 1 MiB of them a frame (one always goes). The GL texture
is the mod's from then on; the DS's coordinates are fractions of its size, so any multiple fits. When 24 MiB (Vita) are in
GL, the ones not drawn for longest make room; when all are in use the largest are sent again without their largest size, one at a time
(`mod_room`); one that has no smaller size to give leaves the original.

### Light textures (`khr_mods_texmake.c`)

A pack of 8 times the size used to cost the Vita most by how it was read: 32-bit texels in rows, no smaller sizes, so a far wall jumped over the whole
texture and nearly every dot went to memory. What the decoder's thread now makes of a picture larger than the original:

- **Smaller sizes**, each the mean of four texels weighted by alpha. A texture whose format only knows on and off stays so in every size, as much of it on as at
  first, and is read without smoothing where it is made smaller: its polygons are drawn without blending, and a half-seen edge was a dark line.
- **DXT1** (4 bits a texel; no see-through ones) or **DXT5** (8 bits), of our own making. A picture in which more than one block in 200 is off by more than 8 of 255 a
  colour keeps its 32 bits (`MODS_TEX_SEEN`, `MODS_TEX_BAD`): small sharp many-coloured things.
- On the Vita, **the GPU's own order** (`mods_tex_place`), all sizes in one block: `vglSetupTexture` takes it as it is, so sending is one copy. Through
  `glCompressedTexImage2D` vitaGL would move the block at each size, while the GPU may still be putting the one before in order.
- **A file** of the result in `ux0:data/khrevita/textures` (`KHR_MODS_CACHE`; on Linux none unless that is set), named by what the PNG begins and ends with (its size,
  palette and checksums; the picture data itself is not read), the original's size and the way it was made. It has a checksum; a damaged one is made anew. 512 MiB at most
  (`KHR_MODS_CACHE_MB`), the oldest go first; when the card is full, nothing more is kept.

The setting `mod_textures` (`KHR_MOD_TEXTURES` goes before it): `light`, `smooth` (no DXT), `plain` (as it was) or `auto`: light on the Vita, smooth in a window, plain headless, so that
headless pictures stay as they were. A picture no list asked for in 120 frames is not decoded any more, and the decoder rests while 12 MiB (Vita) are ready and not yet sent:
a room left early used to fill the memory. A picture that was made ready but finds no room in GL counts among those; when the decoder rests on their account the renderer gives
them back (`mods_make_way`) and asks again half a second later, then one, two, up to 16 seconds: the decoder is what makes another texture smaller for them, and what reads the next room's. (They
used to be kept, and with a pack too large for the room both waited for each other for good.) A texture whose smaller size cannot be had stays as it is and is not asked again. More switches: `KHR_TRACE_MODS=1` (a line for each picture: form, size, time; every 300 pictures the totals), `KHR_MODS_TEX_MB` (the 24 or 128 MiB), `KHR_MODS_AHEAD_MB` (the 12, on Linux 256),
`KHR_MOD_TRILINEAR=0|1`.

Measured on Linux with packs of `tools/texpack.py` for Castle Oblivion's Wonderland room (`oblivion1.txt`, 7,860 to 7,920; 67 textures drawn, 1,780 polygons):

| | plain | light |
|---|---|---|
| bytes in GL for all 67 | 62.3 MiB (24 allowed: many stayed the original) | 15.7 to 16.6 MiB (all shown) |
| read from memory for one 960 x 544 picture, all as solid (a model, `texfetch`: 16 KiB of cache; 4 to 64 KiB say the same) | 11.4 to 12.6 MiB | 0.12 (DXT1) to 0.21 MiB (DXT5) |
| the decoder's thread for one of 1024 x 1024, armhf under qemu | 82 to 113 ms | 612 to 743 ms once, then 2 to 4 ms |
| the picture (also Destiny Islands' beach) | | 1.9 to 3.4 of 255 a dot from plain in the mean, most of it the flicker of far things that is gone; `smooth` against `light` 1.2 to 1.6 |

The memory for one of 1024 x 1024 on its way: about 9 MiB (the PNG, its rows, its texels) as before and 2 to 3 more when it is made ready; 0.7 or 1.4 MiB when it is read.

The software 3D (`KHR_RENDER3D=soft`, and the reference side of `check`) draws the originals and says so at the start.
`KHR_TEX_DUMP=<folder>` writes each texture as it is uploaded, under its number.

## 2D pictures (`khr_mods_sheet.c`)

An indexed PNG's numbers become the tile sheet's texels ("RGCN", 4 or 8 bits), and colours that differ from the file's
palette ("RLCN") change it, before the game loads the file. So 2D stays at the DS's size, and the software and the GPU 2D both show it.

## Sound (`khr_mods_sound.c`, `runtime/khr_sound.c`)

The driver runs as ever; the channels of a replaced sequence are silent and the file is added to the mix with the gain the
game gives that player (volume, fades, pause, stop). Which sequence an ARM7 player has comes from NitroSystem's player
records (kind, number, entry), a stream's from its stream player. Files up to 2 s are kept decoded; longer ones fill a ring of 32,768 frames from
a thread of its own. When the original of a file without loop points is over, the file is heard to its end and not begun again. Headless, it is all done at once on the game's thread, so that `KHR_SOUND_WAV` has it.
`KHR_TRACE_SOUND` prints each sequence's kind, number and entry. Not replaceable: single instrument waves
(khdays-port's `wave/`), and movies' sound but with the movie.

## Tests

- `build/linux/mods_test build/linux` (also `ctest`): a made-up card; two mods in conflict, a broken manifest, wrong sizes and
  kinds, missing files, damaged PNG/WAV/Ogg/LZ, links out of the folder, odd names; 400 sets of files damaged at random.
- `python3 tools/playtest.py --mods <folder>`: the play tests with mods (without it `KHR_MODS=0`, so a player's own mods never
  count). Each script's log is kept beside its pictures.
- Every file of the game as a mod: `tools/mods.py dump --kinds files`, the `files` folder inside a mod, and the play tests with
  `--diff-against` a run without: 0 of 697 shots differ.
- Between the threads: the game's switches mods, the drawing one asks for pictures, the decoder's makes them. What they share in `khr_mods_tex.c` is put and got with atomics (`PUT`, `GET`), so that the
  thread sanitizer can judge it: nothing reported there. The mods folder's path is written once, at the start: the Mods page wrote it anew each time, and a file opened at that moment was not found.
  A picture that could not be read is tried again when its mod is next switched on.
  The same goes for `khr_mods_sound.c`: the audio side asks (`want`), the thread that reads files answers (`have`), and each value is put after what it stands for. `sound_threads` in `mods_test` runs all three
  threads with files whose every sample tells its place: each start must be heard from the first frame, of the right file, with none left out.
- Textures short of room: `modtex_test` (also `ctest`) runs the decoder's thread and the renderer together with a made-up pack larger than GL's room: all shown once smaller, a next room,
  no memory for the smaller ones, two mods switched meanwhile, or twice while the textures are not drawn. It waits for what it wants and gives up only when nothing has changed for 20 seconds. In the game: `KHR_MODS_THREADS=1 KHR_TRACE_HUD=1 KHR_TRACE_MODS=1` with small `KHR_MODS_TEX_MB` and `KHR_MODS_AHEAD_MB`.
- Textures made ready: `mods_test` decodes the DXT blocks again and compares, for every form, order and shape; `mods_test <folder> --time <picture.png>` times them.
- `tools/texpack.py`: a pack of noise, flat colours or enlarged originals (these stay under `build/`) for the textures `KHR_TEX_DUMP` saw.

## Cost

Linux, headless, processor time of `traverse5.txt` to frame 12,000 with the mixer on, six runs each on a busy machine: main 4.4-5.7 s, this
branch with no mods 4.3-5.6 s, with the four examples 4.6-4.8 s. The 48 scripts' saves with no mods are main's, byte for byte.
The start took 1-2 ms with the examples, 24 ms with 5,194 textures, 7 s with 9,253 replaced files (each is opened once). Not measured on the Vita.
