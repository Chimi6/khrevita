# Sound

The game's ARM9 sound code (NitroSDK's `snd`, NitroSystem's `nns/snd`, the game's sound manager) runs as the
decomp's C and talks to the ARM7 over the PXI FIFO's sound tag, as on the DS. The port answers with the ARM7's sound
driver in C, from khdays-port (`port/sound/snd7_*.c`, the DS's sixteen channels in `port/sound/channels.c`), and plays
what the channels make through the host: SDL2 audio on Linux, sceAudioOut on the Vita. The bridge is
`port/runtime/khr_sound.c`; the PXI side stays in `port/runtime/khr_pxi.c`. Branch `sound`.

## The ARM7 driver: Re:coded's is the one khdays-port wrote in C

khdays-port's driver is 358/2 Days' ARM7 binary's sound driver written in C, function by function. Re:coded's ARM7
binary (US BK9E rev 0, 0x2642c bytes at ROM 0x15da00, loaded at 0x02380000) was compared with it:

- **The protocol is the same.** The decomp's ARM9 side has the same `SNDCommand` (next, id, four arguments), 256
  commands, the same 34 command ids (`include/nitro/snd.h`, START_SEQ to READ_DRIVER_INFO), the same arguments packed
  the same way (`SND_SetupChannelPcm` puts the data's whole address in arg 1, as Days'), and the same shared work
  (finished tag, player status, channel status, the players' and global variables). The ARM7's command switch is
  `cmp r0,#0x21` and a table of 34 cases (0x038024c8 here, Days 0x03801f1c).
- **The driver is the same code at other addresses.** The driver's segment (the first autoload segment, 0xfca8 bytes at
  0x037f8000 from binary offset 0x2e4; Days: 0xf4b0 from 0x1e8) was disassembled and each command's routine set beside
  Days': the channel register layer (set up PCM/PSG/noise, stop, volume, timer, pan, master pan, surround, master
  volume, output selector) has the same lengths and the same offsets between routines (0x734 later than Days'); the
  sequencer's prepare, start, stop, pause, skip, allocatable channels, invalidate, player and track parameters
  (0x68c-0x6ac later) differ only in a few instructions' code generation (prepare 0x1c bytes shorter, mute 4; the same
  stores in the same order); the records keep their sizes and fields (channels 0x54, players 0x24 with the tempo at
  +0x18 and the bank at +0x20, tracks 0x40 with the sequence at +0x24/+0x28, alarms 0x40); the sequence interpreter
  dispatches the same command groups (0x80-0xf0, 0x93-0x95, 0xa0-0xa2, 0xe0/0xe1/0xe3); the periodic step is the same
  0xaa8 ticks (5.21 ms); the random number is the same generator.
- **One difference in behaviour:** Re:coded's alarm handler drops a firing whose id no longer matches (a late one after
  a stop) and counts sends the FIFO refused; Days' sent it. The ARM9 alarms stay in `khr_pxi.c` (below), which never
  fires a stopped alarm, so this does not show.
- **The tables the C reads** are found in Re:coded's segment by content and by the code that loads them, and read from
  the user's ROM at start (checked by an FNV-1a of the segment, 0xe57bd428; another ROM turns the sound off with a
  message): the decibel table 0x03807788 (Days 0x03806e84), the shift table 0x03807888, the channel order 0x0380788c,
  the attack table 0x0380789c, the LFO's sine 0x03807764, the master pan's start (-1) 0x03807bf8 and the random seed
  (0x12345678) 0x03807bfc. The BIOS volume table is the ARM9's copy, `data_02052c08` (Days 0x02041588). The ARM7
  addresses in `port/sound/`'s comments are Days', the routines khdays-port wrote the C from.

Changes to khdays-port's files: names (`khr_`), Re:coded's addresses, `snd7_stop` logs once and goes on where it ended
the process (a full alarm list, an out-of-range player or variable, READ_DRIVER_INFO), and in `channels.c` a block
renderer for the mixer (below). Not taken: khdays-port's stream reader (the game's own stream player fills its rings
here, and the channels read them), its reading of mods' sounds (ours is `port/mods/khr_mods_sound.c`, docs/port/mods.md), the DS's 10-bit mixer, the voices past sixteen (`allow_voices` stays
0: notes steal channels as on the DS).

## Time and determinism

Everything runs on the DS bus clock (`khr_bus_cycles`): the driver's 5.21 ms step, its alarms and the channels' timers.
A command list is taken at once (the driver woken, as `SND_COMMAND_IMMEDIATE` asks), so the finished tag moves when the
list is sent, as the stub's did. The ARM9's sound alarms (the streams' and movies' refills) stay in `khr_pxi.c`, timed in
bus cycles exactly as before; before one is delivered the channels are brought up to now, so a ring's quarter has been
played before the game refills it.

What the game now sees that the stub never showed: sequence players playing (shared work +4) until their sequences end,
their variables, the channels' status. On the fast clock (headless, the play tests) the driver runs on the game's thread at
each list, each sound alarm and at delivery points (at most every 1/1000 s of bus time), so runs stay deterministic, and
the play tests' 289 frames are the same as main's (below). No sound is heard on the fast clock; `KHR_SOUND_WAV=<file>`
writes it (48 kHz stereo 16-bit; `KHR_SOUND_WAV_FRAMES=a-b` only while frames a to b show). The fast clock counts bus
cycles at twice the VBlank rate's (`CYCLES_PER_VBLANK` is 2 x 263 x 2130), so a headless WAV runs about twice as long as
the frames it covers would on the DS; pitch and tempo are right for bus time.

## Output

On the host clock the host's audio thread (SDL's callback; on the Vita a thread of its own on the third core, priority
64, sceAudioOut's main port at 48 kHz, 256-frame buffers) brings the driver up to now before each buffer, in steps of
2.5 ms with a spin lock let go between them, and mixes; the game's thread only takes its lists (at the driver's time, at
most one buffer before now: it mixes nothing for them) and the alarm points. With nothing heard (the fast clock, no WAV) the channels are counted, not decoded.
A buffer of silence is kept ahead for
jitter; a device that asks sooner than the host clock has made its samples gets them after a short wait (SDL's disk
driver does); one that falls far behind skips (counted). While the settings menu holds the game the sound stops and
resumes where it was.

The mixer is the PC's way of khdays-port's `mix_pc.c` (each channel read at the instant of each output sample, volume,
divider and pan at full precision, a limiter at 0.98 of full scale instead of clipping), done channel by channel over
blocks of up to 512 output samples (`khr_sound_hw_render_channel`: the channel's state in registers, PCM and ADPCM
samples decoded inline) with the register-derived gains worked out once per run; the output is the same, sample for
sample, as stepping every channel to each output sample (checked: identical WAVs). Channels are read between their
samples with the Catmull-Rom cubic on Linux, linearly on the Vita (`KHR_SOUND_SMOOTH`: 0 held as the DS does, 1 cubic,
2 linear). SOUNDCNT's output selectors (channels 1 and 3 routed apart) are not modelled; the game leaves them 0.

Switches: `KHR_SOUND=0` (the stub's answers, no driver), `KHR_SOUND_OUT=0` (no output device; `1` opens one headless,
e.g. with `SDL_AUDIODRIVER=disk`), `KHR_SOUND_RATE`, `KHR_SOUND_SMOOTH`, `KHR_SOUND_CORE` (Vita, default 2),
`KHR_TRACE_SOUND` (each channel start, each sequence prepared or stopped with its ARM7 and sound archive players, each
player's tempo), `KHR_TRACE_AUDIO` (the Vita audio thread's first buffers). With `KHR_PROF` each report adds a `sound:`
line: buffers, underruns, skips, drops, the driver's and mixer's milliseconds a second on the audio thread and on the
game's, time waiting for the lock, channel samples a second.

## Volumes

Settings menu > Sound (`docs/port/layouts.md`): master volume, music, effects and voices, 0-100 % in steps of 10, kept
in `settings.txt` as `volume`, `volume_music`, `volume_sfx`. What a channel plays is told apart by the sound archive's
players (`sound_data.sdat`'s INFO; this ROM's): 0 `PLAYER_BGM` and 1 `PLAYER_BGM_EVENT` are music, 2-6 (`PLAYER_SE`,
`_SE_AW`, `_WEAPON`, `_GIMMICK`, `_SE_EVENT`) and 7-10 (`PLAYER_VO1-4`, which also carry battle effects) effects and
voices. A note's ARM7 player is found on NitroSystem's sequence player of that number (`data_0205d8b8`, 16 of 0x44
bytes: the archive player at +4 as a pointer into `data_0205dcf8`'s 32 of 0x24, the ARM7 player at +0x3c). Channels the
game sets up itself: the stream players' (6-7 `PLAYER_STRM_BGM`, the title; 13-14 `PLAYER_STRM`, the world jingles: music;
11-12 `PLAYER_STRM_V01`, the 67 voice lines: effects and voices) and the movies' (0-1: music). A note its track let go
keeps the category it had.

## What plays, and the checks (Linux, headless WAVs under `build/sound/`, never committed)

| What | Where | Check |
|---|---|---|
| Title music | stream `Title_BGM_PCM8` on channels 6-7, PCM8, timer 0xfe00 (32,728 Hz), looped ring | heard from the title (WAV level from ~frame 900) |
| Opening and Disney Castle movies | channels 0-1, PCM16, timer 0xfe01, set up by ov022's `startStereoPcmStream` with alarm 0; the game sets their volume | level through the movie (`movie.wav`, frames 1831-2620), 98 % of the energy under 4 kHz, no clipping |
| Field music | sequence on player 0 (`PLAYER_BGM`, bank 0x09d922c0), tempo 156 | the music-only WAV's onset autocorrelation peaks at 1.54 s, four beats at 156 bpm (0.385 s a beat); bus time |
| Battle effects | sequence archives on archive players 2-11 (e.g. 0x09d52ad4, 0x09d577cc, 0x09d61ef8) | effects-only WAV of frames 21,100-21,600 has level throughout |
| A voice line | stream on channels 11-12 (`PLAYER_STRM_V01`), timer 0xfc00 (16,364 Hz), frames 14,738-14,810 (Disney Castle) | no energy above the stream's 8.2 kHz Nyquist (0.1 %, the effects mixed in): played at its rate |

The first battle's run prepares 427 sequences on all 16 ARM7 players, players reused as sequences end; the channel trace
shows 7,701 channel starts. Pitch: the timers come from the driver's `calc_timer` and the BIOS pitch table (khdays-port
checked both against a BIOS dump and the interpreted driver); the streams' timers from their files.

**Play tests** (`tools/playtest.py`, the 15-script chain): 289 shots, 0 changed against main's gallery of c8f1892,
and the 15 scripts' saves the same byte for byte as main's build (a copy of the runner that keeps the chain's saves, not
checked in). A run writing a WAV (the mixer on) shows the same frames as one without (first battle, frame 25,800): the
channels counted without decoding (`khr_sound_hw_skip_channel`, when nothing is heard) move exactly as decoded ones. The
driver costs headless runs about 15 % (`first_battle.txt` to 26,000: 4.8 s -> 5.5 s).

## Vita (real clock, 444 MHz)

Scripted to the scene on the fast clock (`KHR_FAST_UNTIL`, the `traverse4.txt` save as `test.sav`), then the real clock
with the sound heard; Widescreen with the minimap (docs/port/vita.md "60 in fields and battles"):

| Scene | drawn fps | audio thread (core 2) | game thread | underruns | channels |
|---|---|---|---|---|---|
| First District field (`t5_field.txt` to 4,400; measured with the earlier mixer, before the last cuts) | 59.8 | 333 ms/s (33 %) | 0.3-1 ms/s | 0 | ~13 mixed |
| backdoor sector's Shadow fight (`t5_battle.txt`, 4,300-5,300) | 59.8 | 243 ms/s (24 %) | 0.6-0.9 ms/s | 0 | 15 mixed, ~495,000 channel samples/s |
| title screen (real clock from start) | 59.8 | 43-61 ms/s | 0-8 ms/s | 0 | 2 (the title stream) |

The game thread's share is the alarm points' catch-up and the lists (under 0.1 % of a VBlank); the audio thread has the
third core to itself. Its cost is mostly the channels themselves (~90 cycles a channel sample with the mix); the first
version stepped every channel to each output sample and used a semaphore (7 us a system call) as the lock, 58 % of the
core; channel-major blocks, inline PCM/ADPCM steps, linear reads, one-pass category lookups and a spin lock brought it to
24 %. No crackles: 0 underruns and 0 skips in every window of every run since the skip threshold was raised (it was 4
buffers; the Vita's sceAudioOut returns in bursts).

Since 2026-12-22 (branch `vita-eff`) the linear channels are read in integers with their state in registers
(`khr_sound_hw_render_linear`; ADPCM by a table of differences), summed four samples at a time with NEON, and a block the limiter has
nothing to do in goes straight to the ring: 25 % -> 15 % of core 2 at 444 MHz in the field with 15 channels. `sound_test`
(`tools/arm.sh test`) compares it with the float version: the same channel state after every block, samples within 5 of 65,536.

## Left

- Movie audio is the game's own (its ring and its alarm); the sync is the game's, not checked against the frames on the
  device by ear.
- Capture units are not modelled (the game sets none up in the play tests); SOUNDCNT's output selectors neither.
- On the fast clock the sound runs at bus time, which the fast clock counts at twice the VBlank rate; harmless for the
  WAV checks, noted for anyone timing sound against frames headless.

## The title's button sound (2026-12-24)

New Game and Continue start a harsh shimmer of 4 to 5 s. The owner heard it as broken. It is the DS's: loudness, pitch and spectrum of the emulated DS, the port on x86 and on armhf (the NEON
path) agree, and what the console's audio port was given has the same shape. `KHR_SOUND_TAP=<file>:<frame>:<seconds>` keeps that in memory and writes it at the end (`KHR_SOUND_WAV` writes as it plays and holds the
sound's thread up on the Vita).
