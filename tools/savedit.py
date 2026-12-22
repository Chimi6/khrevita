#!/usr/bin/env python3
"""Decode and edit a Re:coded save file (docs/port/avatar_sector.md "The save").

    python3 tools/savedit.py show SAVE [--slot N] [--floors]
    python3 tools/savedit.py verify SAVE
    python3 tools/savedit.py edit IN OUT [--slot N] CHANGES...

`edit` never touches IN: it writes OUT (which must be another path; --force to replace an existing one) with the
slot's digest and its mirror copy made anew. Saves are game data: keep them under build/ (gitignored).

The file (64 KiB): four 8-byte signatures, then two slots of two identical copies, 0x3c18 bytes each: a magic word,
the SHA-1 of the payload, the payload (0x3760 bytes), padding. The game reads the first copy and falls back to the
second when the digest is wrong (PollCardThreadResult_02027060). Standard library only."""
import argparse
import hashlib
import struct
import sys
from pathlib import Path

SIGNATURE = b"KHRECODE" * 4
FILE_SIZE = 0x10000
AREA = 0x20            # the first copy
BLOCK = 0x3c18         # one copy: magic, digest, payload, padding
MAGIC = 0xc3f793a3
DATA = 0x18            # payload offset in a copy
DATA_SIZE = 0x3760

# payload offsets (g_saveBits_0205fe0c + ...)
AVATAR = 0xcb4         # ContextConfig: 90 floor records, then the sector's state (func_ov002_02066fe0)
FLOOR_SIZE = 0x4c
MAX_LETTERS = 90
MAX_FLOORS = 100
STATE = AVATAR + 0x1ac8
MY_PARTS = 0x276c      # the player's avatar: 16 bytes of packed part numbers (func_ov002_02066fc8)
PLAY_TIME = 0x28c8
EXP = 0x28cc
MUNNY = 0x28d0
LEVEL_UPS = 0x28d6     # level ups earned from EXP so far (ApplyPendingLevelUps_0206ccd8)
ITEM_COUNTS = 0x28d8   # one byte per record category
CELLS = 0x2c6d         # the Stat Matrix's cells: item category - 0x90, -1 empty (AcquireMapLayout_020506dc)
CELL_COUNT = 200
ITEM_LEVEL_UP = 0x90

# global bit offsets (most significant bit of each word first)
BIT_FLOOR_REACHED = (0x9f0, 7)   # highest Avatar Sector floor cleared (func_ov002_02067524)
BIT_CLEARED = 0xbea              # the story is finished
BIT_CHAPTER = (0xf38, 4)
BIT_MODE = (0x1a00, 2)           # which progress block the slot resumes from
PROGRESS_SIZE = 0xf00            # bits per progress block
BIT_ROOM = (0x330b, 10)
BIT_ENTRY = (0x3315, 10)

# bit fields of the sector's state, least significant first: (word, shift, width)
STATE_FIELDS = {
    "letters": (0, 0, 7), "title": (0, 7, 4), "infected": (0, 26, 1), "happiness": (1, 6, 7),
    "bosses_seen": (2, 4, 10), "bosses_cleared": (2, 14, 10),
}
# ... and of a floor record's word at +0x38
FLOOR_FIELDS = {
    "title": (0, 4), "level": (4, 5), "challenge": (9, 5), "code": (14, 3), "seen": (17, 1), "infects": (18, 1),
    "cleared": (19, 1), "emblem": (20, 4), "fixed": (24, 1),
}
CODES = ["Breezy", "Twisty", "Tricky", "Sparkly", "Feisty", "Bumpy"]


class SaveError(Exception):
    pass


class Slot:
    """One slot's payload, with the game's field accessors."""

    def __init__(self, data):
        if len(data) != DATA_SIZE:
            raise SaveError("payload is %d bytes, not %d" % (len(data), DATA_SIZE))
        self.data = bytearray(data)

    def word(self, off):
        return struct.unpack_from("<I", self.data, off)[0]

    def set_word(self, off, value):
        struct.pack_into("<I", self.data, off, value)

    # ReadPackedBitField_0202d4c4 / WritePackedBits_0202d560: bit 0 is a word's most significant bit
    def bits(self, start, width):
        value = 0
        for b in range(start, start + width):
            value = value << 1 | (self.word(b // 32 * 4) >> (31 - b % 32)) & 1
        return value

    def set_bits(self, start, width, value):
        if start < 0 or start + width > DATA_SIZE * 8:
            raise SaveError("bits 0x%x+%d lie outside the payload" % (start, width))
        if not 0 <= value < 1 << width:
            raise SaveError("%d does not fit in %d bits" % (value, width))
        for i in range(width):
            b = start + i
            off, mask = b // 32 * 4, 1 << (31 - b % 32)
            w = self.word(off)
            self.set_word(off, w | mask if value >> (width - 1 - i) & 1 else w & ~mask)

    def progress(self, field):
        """The offset of a story progress field in the block the slot resumes from."""
        start, width = field
        return self.bits(*BIT_MODE) * PROGRESS_SIZE + start, width

    def state(self, name):
        w, shift, width = STATE_FIELDS[name]
        return self.word(STATE + w * 4) >> shift & (1 << width) - 1

    def set_state(self, name, value):
        w, shift, width = STATE_FIELDS[name]
        mask = (1 << width) - 1
        if not 0 <= value <= mask:
            raise SaveError("%s: %d does not fit in %d bits" % (name, value, width))
        off = STATE + w * 4
        self.set_word(off, self.word(off) & ~(mask << shift) | value << shift)

    # ---- the Stat Matrix

    def cells(self):
        return list(struct.unpack_from("<%db" % CELL_COUNT, self.data, CELLS))

    def level(self):
        """The level shown: one, plus one per Level Up chip installed (a linked CPU's doubling is not counted)."""
        return min(1 + self.cells().count(0), 99)

    def set_level(self, level):
        """Install or remove Level Up chips in free cells of the matrix."""
        if not 1 <= level <= 99:
            raise SaveError("level %d is not in 1-99" % level)
        cells = self.cells()
        have = cells.count(0)
        want = level - 1
        for i in range(CELL_COUNT - 1, -1, -1):
            if have < want and cells[i] == -1:
                cells[i], have = 0, have + 1
            elif have > want and cells[i] == 0:
                cells[i], have = -1, have - 1
        if have != want:
            raise SaveError("the matrix has no room for %d Level Up chips" % want)
        struct.pack_into("<%db" % CELL_COUNT, self.data, CELLS, *cells)
        self.data[ITEM_COUNTS + ITEM_LEVEL_UP] = max(self.data[ITEM_COUNTS + ITEM_LEVEL_UP], want)
        self.set_bits(ITEM_LEVEL_UP, 1, 1)

    # ---- the Avatar Sector

    def floor_count(self):
        """Floors in the list, the SP challenge floor after every nine letters included (InitPanelScene_0206c480)."""
        n = self.state("letters")
        return n + (n + (n + 1) // 10 + 1) // 10

    def record(self, letter):
        off = AVATAR + letter * FLOOR_SIZE
        rec = {"name": unpack_text(self.data[off:off + 0xf]), "message": unpack_text(self.data[off + 0xf:off + 0x36]),
               "parts": bytes(self.data[off + 0x3c:off + 0x4c]), "met": self.data[off + 0x36] | self.data[off + 0x37] << 8}
        w = self.word(off + 0x38)
        for k, (shift, width) in FLOOR_FIELDS.items():
            rec[k] = w >> shift & (1 << width) - 1
        return rec

    def set_record(self, letter, rec):
        off = AVATAR + letter * FLOOR_SIZE
        w = 0
        for k, (shift, width) in FLOOR_FIELDS.items():
            v = rec.get(k, 0)
            if not 0 <= v < 1 << width:
                raise SaveError("floor record %d: %s %d does not fit in %d bits" % (letter, k, v, width))
            w |= v << shift
        if rec.get("code", 0) >= len(CODES):
            raise SaveError("floor code %d is not in 0-5" % rec["code"])
        body = pack_text(rec["name"], 10) + pack_text(rec.get("message", ""), 26) + struct.pack("<HI", rec.get("met", 0), w)
        self.data[off:off + FLOOR_SIZE] = body + rec["parts"]

    def set_avatar_floors(self, letters, codes=None, challenges=None, names=None):
        """Fill the sector with letters 1..n (AppendProfileHistory_02066ff8's records): each a made-up avatar with
        the player's own parts. The name seeds the floor's rooms, so every floor has its own."""
        if not 0 <= letters <= MAX_LETTERS:
            raise SaveError("%d letters: the sector holds 0-%d" % (letters, MAX_LETTERS))
        codes = codes or list(range(len(CODES)))
        challenges = challenges or [0]
        names = names or ["Floor"]
        self.data[AVATAR:AVATAR + MAX_LETTERS * FLOOR_SIZE] = bytes(MAX_LETTERS * FLOOR_SIZE)
        for i in range(letters):
            self.set_record(i, {
                "name": "%s %d" % (names[i % len(names)], floor_of_letter(i)), "message": "Made by savedit.py",
                "parts": bytes(self.data[MY_PARTS:MY_PARTS + 16]), "code": codes[i % len(codes)],
                "challenge": challenges[i % len(challenges)], "met": pack_date(2011, 1, 11),
            })
        self.set_state("letters", letters)
        self.set_avatar_reached(min(self.bits(*BIT_FLOOR_REACHED), self.floor_count()))

    def set_avatar_reached(self, floor):
        """Mark floors 1..floor cleared, as RecordPanelClear_02070f50 leaves them: floor + 1 is then open."""
        if not 0 <= floor <= self.floor_count():
            raise SaveError("floor %d: the sector has %d floors" % (floor, self.floor_count()))
        self.set_bits(*BIT_FLOOR_REACHED, floor)
        self.set_state("title", min(floor // 10, 10))
        bosses = (1 << floor // 10) - 1
        self.set_state("bosses_cleared", bosses)
        self.set_state("bosses_seen", self.state("bosses_seen") | bosses)
        for i in range(self.state("letters")):
            off = AVATAR + i * FLOOR_SIZE + 0x38
            done = floor_of_letter(i) <= floor
            self.set_word(off, self.word(off) & ~(1 << 19) | done << 19 | done << 17)


def floor_of_letter(letter):
    """The floor (1-99) of the letter with this index (0-89): every tenth floor is not a letter's."""
    return letter + letter // 9 + 1


# the high bytes a stored character can have (data_ov002_0206ad7c), by the four bits kept of them
PAGES = (0xf0, 0x00, 0x01, 0x02, 0x20, 0x21, 0x22, 0x25, 0x26, 0x30, 0xe0, 0xff, 0x03)


def pack_text(text, chars):
    """PackWideChars12_02065ff4: two UTF-16 characters in three bytes, the rest filled with NULs."""
    codes = [ord(c) for c in text]
    if len(codes) > chars or any(c >> 8 not in PAGES for c in codes):
        raise SaveError("text %r: at most %d characters of the pages the game stores" % (text, chars))
    codes = [PAGES.index(c >> 8) << 8 | c & 0xff for c in codes + [0] * (chars - len(codes))]
    return b"".join(bytes((a & 0xff, b & 0xff, a >> 4 & 0xf0 | b >> 8)) for a, b in zip(codes[::2], codes[1::2]))


def unpack_text(data):
    out = []
    for i in range(0, len(data), 3):
        a, b, high = data[i:i + 3]
        for low, page in ((a, high >> 4), (b, high & 15)):
            out.append(chr(PAGES[page] << 8 | low) if page < len(PAGES) else "?")
    return "".join(out).split("\0")[0]


def pack_date(year, month, day):
    """A floor record's "Last Met" date (CardInfo, AddReceivedPlayerCard_020721ec)."""
    return year - 2000 | month << 7 | day << 11


class Save:
    """A save file. slots[i] is a Slot, or None when the slot is empty or both copies are damaged."""

    def __init__(self, raw):
        if len(raw) != FILE_SIZE or raw[:0x20] != SIGNATURE:
            raise SaveError("not a Re:coded save (64 KiB starting with the KHRECODE signature)")
        self.raw = bytearray(raw)
        self.slots = [self._read(n) for n in range(2)]

    def copy_ok(self, slot, copy):
        off = AREA + (slot * 2 + copy) * BLOCK
        block = self.raw[off:off + BLOCK]
        return (struct.unpack_from("<I", block)[0] == MAGIC
                and hashlib.sha1(block[DATA:DATA + DATA_SIZE]).digest() == block[4:DATA])

    def _read(self, slot):
        for copy in range(2):
            if self.copy_ok(slot, copy):
                off = AREA + (slot * 2 + copy) * BLOCK + DATA
                return Slot(self.raw[off:off + DATA_SIZE])
        return None

    def store(self, slot):
        """Write a slot's payload into both copies with its digest (BeginSaveSlotWrite_02027110)."""
        data = bytes(self.slots[slot].data)
        for copy in range(2):
            off = AREA + (slot * 2 + copy) * BLOCK
            self.raw[off:off + DATA + DATA_SIZE] = struct.pack("<I", MAGIC) + hashlib.sha1(data).digest() + data

    def slot(self, number):
        if self.slots[number] is None:
            raise SaveError("slot %d is empty" % (number + 1))
        return self.slots[number]


def describe(s, floors=False):
    t = s.word(PLAY_TIME)
    lines = [
        "play time %d:%02d:%02d, munny %d, EXP %d" % (t // 3600, t // 60 % 60, t % 60, s.word(MUNNY), s.word(EXP)),
        "level %d (%d Level Up chips installed, %d owned; %d levels earned)" % (
            s.level(), s.cells().count(0), s.data[ITEM_COUNTS + ITEM_LEVEL_UP], s.data[LEVEL_UPS]),
        "story: room %d entry %d, chapter %d, %s" % (
            s.bits(*s.progress(BIT_ROOM)), s.bits(*s.progress(BIT_ENTRY)), s.bits(*BIT_CHAPTER),
            "finished" if s.bits(BIT_CLEARED, 1) else "not finished"),
        "Avatar Sector: %d floors (%d letters), cleared to floor %d, title %d, happiness %d%s" % (
            s.floor_count(), s.state("letters"), s.bits(*BIT_FLOOR_REACHED), s.state("title"), s.state("happiness"),
            ", infected" if s.state("infected") else ""),
    ]
    if floors:
        for i in range(s.state("letters")):
            r = s.record(i)
            lines.append("  floor %2d  %-7s challenge %2d  %-10s %s%s" % (
                floor_of_letter(i), CODES[r["code"]] if r["code"] < 6 else "code %d" % r["code"], r["challenge"],
                r["name"], "cleared" if r["cleared"] else "", " new" if not r["seen"] else ""))
    return "\n".join(lines)


def parse_bits(text):
    """OFFSET:WIDTH=VALUE (any base)."""
    try:
        where, value = text.split("=")
        start, _, width = where.partition(":")
        return int(start, 0), int(width or "1", 0), int(value, 0)
    except ValueError:
        raise argparse.ArgumentTypeError("%r is not OFFSET[:WIDTH]=VALUE" % text)


def apply_edits(s, a):
    for name, off, limit in (("munny", MUNNY, 999999), ("exp", EXP, 99999999)):
        value = getattr(a, name)
        if value is not None:
            if not 0 <= value <= limit:
                raise SaveError("%s %d is not in 0-%d" % (name, value, limit))
            s.set_word(off, value)
    if a.level is not None:
        s.set_level(a.level)
    if a.room is not None:
        s.set_bits(*s.progress(BIT_ROOM), a.room)
    if a.entry is not None:
        s.set_bits(*s.progress(BIT_ENTRY), a.entry)
    if a.chapter is not None:
        s.set_bits(*BIT_CHAPTER, a.chapter)
    if a.cleared is not None:
        s.set_bits(BIT_CLEARED, 1, a.cleared)
    if a.avatar_letters is not None:
        s.set_avatar_floors(a.avatar_letters, a.avatar_codes, a.avatar_challenges, a.avatar_names)
    if a.avatar_reached is not None:
        s.set_avatar_reached(a.avatar_reached)
    if a.happiness is not None:
        if not 0 <= a.happiness <= 100:
            raise SaveError("happiness %d is not in 0-100" % a.happiness)
        s.set_state("happiness", a.happiness)
    for start, width, value in a.bits or []:
        s.set_bits(start, width, value)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("show", help="print the slots")
    p.add_argument("save")
    p.add_argument("--slot", type=int, choices=[1, 2])
    p.add_argument("--floors", action="store_true", help="list the Avatar Sector's letters")
    p = sub.add_parser("verify", help="check every copy's digest; exit 1 when one is wrong")
    p.add_argument("save")
    p = sub.add_parser("edit", help="write a changed copy")
    p.add_argument("save")
    p.add_argument("out")
    p.add_argument("--slot", type=int, choices=[1, 2], default=1)
    p.add_argument("--force", action="store_true", help="replace OUT when it exists")
    p.add_argument("--munny", type=int)
    p.add_argument("--exp", type=int)
    p.add_argument("--level", type=int, help="install Level Up chips in the Stat Matrix's free cells")
    p.add_argument("--room", type=int, help="the room to resume in (world * 100 + room)")
    p.add_argument("--entry", type=int, help="the entry point there")
    p.add_argument("--chapter", type=int, help="chapters finished (0-15)")
    p.add_argument("--cleared", type=int, choices=[0, 1], help="the story is finished")
    p.add_argument("--avatar-letters", type=int, help="fill the Avatar Sector with this many letters' floors (0-90; "
                   "a boss floor follows every nine: 90 make 100 floors)")
    p.add_argument("--avatar-codes", type=lambda t: [int(c) for c in t.split(",")],
                   help="their floor codes, repeated (0 Breezy, 1 Twisty, 2 Tricky, 3 Sparkly, 4 Feisty, 5 Bumpy; "
                   "default 0,1,2,3,4,5)")
    p.add_argument("--avatar-challenges", type=lambda t: [int(c) for c in t.split(",")],
                   help="their floor challenges, repeated (0-31, default 0)")
    p.add_argument("--avatar-names", type=lambda t: t.split(","),
                   help="their avatars' names, repeated, each with its floor's number after it: a floor's rooms follow "
                   "from the name and the parts (default Floor)")
    p.add_argument("--avatar-reached", type=int, help="floors cleared so far: the next one is open")
    p.add_argument("--happiness", type=int)
    p.add_argument("--bits", type=parse_bits, action="append", metavar="OFFSET[:WIDTH]=VALUE",
                   help="any global flag (IsGlobalPackedBitSet_02027304's numbering); repeatable")
    a = ap.parse_args(argv)
    try:
        save = Save(Path(a.save).read_bytes())
        if a.command == "show":
            for n in [a.slot - 1] if a.slot else range(2):
                print("slot %d: %s" % (n + 1, describe(save.slots[n], a.floors).replace("\n", "\n  ")
                                       if save.slots[n] else "empty"))
        elif a.command == "verify":
            bad = 0
            for n in range(2):
                ok = [save.copy_ok(n, c) for c in range(2)]
                empty = [not any(save.raw[AREA + (n * 2 + c) * BLOCK:][:0x20]) for c in range(2)]
                words = ["ok" if o else "empty" if e else "damaged" for o, e in zip(ok, empty)]
                print("slot %d: copy 1 %s, copy 2 %s" % (n + 1, *words))
                bad += "damaged" in words
            return 1 if bad else 0
        else:
            out = Path(a.out)
            if out.exists() and (out.samefile(a.save) or not a.force):
                raise SaveError("%s exists: edits go to a new file" % out)
            apply_edits(save.slot(a.slot - 1), a)
            save.store(a.slot - 1)
            out.write_bytes(save.raw)
            print("slot %d: %s" % (a.slot, describe(save.slots[a.slot - 1]).replace("\n", "\n  ")))
    except (SaveError, OSError) as e:
        print("savedit: %s" % e, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
