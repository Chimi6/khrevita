# US gap inventory (by code bytes)

What the US (`BK9E`) decomp does not yet have as C, measured in ARM9 code bytes
from the decomp's own configs and registries. No ROM is needed.

Decomp commit: `573efa6fd1f6ee10a2cf47d63593f8c7b9c24f06`.

Regenerate (writes `build/gen/gaps.json`, then prints the tables below):

    python3 -m tools.gen gaps && python3 -m tools.gen summary

## Totals

| | Bytes |
|---|---:|
| Analysed code (108 modules, 10,359 functions) | 1,768,220 |
| C (functions registered in `matches.json`) | 1,619,974 |
| Gaps | 148,246 |

| Gap kind | Bytes | Pieces | Meaning |
|---|---:|---:|---|
| `unidentified` | 120,684 | 1,100 | code-range bytes inside no function in `symbols.txt` |
| `asm` | 22,966 | 75 (171 functions) | functions covered only by `asm_matches.json` (original assembly) |
| `unmatched` | 4,596 | 11 (15 functions) | identified functions with no registered unit |

The numbers agree with the decomp's own `PROGRESS.md` (C 1,619,974 / 1,768,220,
verified assembly 22,966). C bytes plus gaps equal the analysed code bytes exactly.

Adjacent gaps of one kind in one module are merged into one piece. Of the 1,100
`unidentified` pieces, 1,039 are 4 bytes or less (2,078 bytes, alignment padding
between functions); the real unidentified code is a few large blocks, mostly in
`ov022` (one block of 44,956 bytes at 0x020ac1a0) and `ov041` (one of 42,644 bytes
at 0x020c38fc plus several of 2-6 KB).

## Top 15 modules by gap bytes

| Module | Gap bytes | unmatched | asm | unidentified |
|---|---:|---:|---:|---:|
| ov041 | 60,352 | 0 | 0 | 60,352 |
| ov022 | 53,554 | 504 | 4,600 | 48,450 |
| arm9 | 18,600 | 1,100 | 15,088 | 2,412 |
| ov104 | 7,004 | 0 | 624 | 6,380 |
| itcm | 3,900 | 0 | 2,642 | 1,258 |
| ov034 | 1,978 | 1,972 | 0 | 6 |
| ov001 | 700 | 0 | 0 | 700 |
| ov003 | 514 | 504 | 0 | 10 |
| ov015 | 384 | 384 | 0 | 0 |
| ov021 | 182 | 0 | 0 | 182 |
| ov077 | 154 | 132 | 0 | 22 |
| ov017 | 104 | 0 | 0 | 104 |
| ov016 | 80 | 0 | 0 | 80 |
| ov032 | 50 | 0 | 0 | 50 |
| ov036 | 50 | 0 | 0 | 50 |

## Unmatched functions

`arm9`: func_02002088, func_02009c4c, func_02016cac, func_02017a58,
func_02021c94, func_02021dc4. `ov003`: func_ov003_02064c10, func_ov003_02064e00.
`ov015`: func_ov015_02073e1c, func_ov015_02075034, func_ov015_02075098.
`ov022`: func_ov022_020a8ce0, func_ov022_020a8ed0. `ov034`: func_ov034_020ba3e0
(1,972 bytes, the largest). `ov077`: func_ov077_020c5c1c.

## How it is computed

Functions are keyed by (module, name), never by address alone: overlays share DS
addresses. Per module, each function is C (a `matches.json` entry), `asm` (only an
`asm_matches.json` entry) or `unmatched`; code-range bytes outside every function
are `unidentified`. Intervals never merge across modules. The report records the
decomp commit, and `summary` refuses a report written for another commit.
