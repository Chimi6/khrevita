#!/usr/bin/env python3
"""Tag Mode over the local network, tried with two copies at once on this machine (docs/port/avatar_sector.md "Over Wi-Fi").

    tools/container.sh run python3 tools/tagtest.py --rom <rom.nds> --save build/saves/awakening.sav

Each trial starts two copies, headless but on the real clock, from the same save with two names, messages and avatars, and plays
both into Tag Mode. Then each one's save must hold a letter from the other, with the other's name, message and avatar. The trials
run side by side (each on a port of its own) and take some four minutes together:
  plain   nothing in the way; the letters are opened and scratched
  loss    20 packets in a hundred are lost on either side
  killed  one copy is killed as soon as they are linked: the other goes on, leaves Tag Mode and saves
  frozen  one copy stands still from then on (no goodbye, its sockets open): the same
  alone   one copy, the network on: no letter, it leaves and saves
  note    b has a letter of a's from yesterday with another note (twice, and others round them): the balloon is opened, the later one has the new note and
          nothing else has changed; no scratch card
  today   the same, but the letter is from today: it stays as it is
  crowd   90 letters, a's in the middle; left with the balloon hanging: still 90, the note in its place
Pictures, logs and saves go to --out (game data: under build/). Standard library only."""
import argparse
import os
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import savedit  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
PEOPLE = {  # name, message, and changes to the save's avatar: bits of its second word (shift, width, value)
    "a": ("Riku", "Hi from A", ()),
    "b": ("Kairi", "Greetings from B, to all!", ((8, 8, 0x30), (26, 6, 5))),
}
SHOTS = {"tag1.txt": "3380,3600,5000,7000,8700,8950,9350,9700,10000", "tag2.txt": "3380,3600,5000,7000,8450,8700,9040,9500,10850,11550,11900",
         "tag3.txt": "3380,6950,7150,7400,7800,8700,10000"}
TRIALS = {"plain": "tag2.txt", "loss": "tag1.txt", "killed": "tag1.txt", "frozen": "tag1.txt", "alone": "tag1.txt",
          "note": "tag3.txt", "today": "tag1.txt", "crowd": "tag1.txt"}
NOTES = ("note", "today", "crowd")
DAY = "2026-12-24T12:00:00"
YESTERDAY, TODAY = savedit.pack_date(2026, 12, 23), savedit.pack_date(2026, 12, 24)


def letter_from(other, message, met):
    """A letter of that copy's avatar, its floor seen and cleared."""
    return dict(name=PEOPLE[other.who][0], message=message, parts=other.parts, met=met, title=3, level=2, challenge=7, code=4, seen=1, cleared=1, emblem=5)


def put_letters(path, count, places):
    """So many letters in the save, made up but for `places`: {index: record}."""
    save = savedit.Save(path.read_bytes())
    save.slots[0].set_avatar_floors(count)
    for i, letter in places.items():
        save.slots[0].set_record(i, letter)
    save.store(0)
    path.write_bytes(bytes(save.raw))


def prepare(source, out, changes):
    save = savedit.Save(source.read_bytes())
    slot = save.slots[0]
    slot.set_avatar_floors(0)
    word = slot.word(savedit.MY_PARTS + 4)
    for shift, width, value in changes:
        word = word & ~(((1 << width) - 1) << shift) | value << shift
    slot.set_word(savedit.MY_PARTS + 4, word)
    save.store(0)
    out.write_bytes(bytes(save.raw))


class Copy:
    def __init__(self, a, trial, number, who, wifi=1, loss=None, script=None, more=None, kept=None, message=None, binary=None, begin=True):
        """`kept`: the save of an earlier visit, to go on from; `message`: another note than the one in PEOPLE; `binary`: another build."""
        loss = loss if loss is not None else 20 if trial == "loss" else 0
        self.who, self.dir = who, a.out / trial / who
        self.dir.mkdir(parents=True, exist_ok=True)
        self.save = self.dir / "game.sav"
        name, first, changes = PEOPLE[who]
        self.message = first if message is None else message
        if kept:
            shutil.copyfile(kept, self.save)
        else:
            prepare(a.save, self.save, changes)
        self.parts = bytes(savedit.Save(self.save.read_bytes()).slots[0].data[savedit.MY_PARTS:savedit.MY_PARTS + 16])
        script = script or TRIALS[trial]
        self.env = dict(os.environ, KHR_HEADLESS="1", KHR_FAST="0", KHR_RTC=DAY, KHR_INPUT="@tools/input/" + script,
                        KHR_DUMP_FRAME=SHOTS[script], KHR_DUMP_DIR=str(self.dir), KHR_SAVE=str(self.save), KHR_SET_TAG_WIFI=str(wifi),
                        KHR_SET_PLAYER_NAME=name, KHR_SET_PLAYER_MESSAGE=self.message, KHR_TAG_PORT=str(a.port + number),
                        KHR_TAG_LOSS=str(loss))
        self.env.update(more or {})
        self.log, self.command = self.dir / "log.txt", [binary or a.binary, a.rom]
        if begin:
            self.begin()

    def begin(self):
        self.before = self.letters()
        self.process = subprocess.Popen(self.command, cwd=ROOT, env=self.env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                        stderr=self.log.open("wb"))

    def linked(self):
        return any(w in self.log.read_bytes() for w in (b" came (", b"found, joined ("))

    def letters(self):
        slot = savedit.Save(self.save.read_bytes()).slots[0]
        return [slot.record(i) for i in range(slot.state("letters"))]


def is_from(letter, other):
    return (letter["name"], letter["message"], letter["parts"]) == (PEOPLE[other.who][0], other.message, other.parts)


def renewed(copy, at, other, day):
    """The letters as before, but for this one, which has the other's note now and the day."""
    return copy.letters() == [dict(x, message=other.message, met=day) if i == at else x for i, x in enumerate(copy.before)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rom", required=True)
    ap.add_argument("--save", type=Path, required=True, help="a save with slot 1 in use")
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--out", type=Path, default=ROOT / "build/tagtest")
    ap.add_argument("--port", type=int, default=27300)
    ap.add_argument("--trials", nargs="+", choices=list(TRIALS), default=list(TRIALS))
    a = ap.parse_args()
    a.out, a.save = a.out.resolve(), a.save.resolve()
    runs = {t: [Copy(a, t, i, w, begin=False, script="tag1.txt" if t == "note" and w == "a" else None) for w in ("a" if t == "alone" else "ab")]
            for i, t in enumerate(a.trials)}
    everyone = [c for copies in runs.values() for c in copies]
    for t in NOTES:
        if t in runs:
            old = letter_from(runs[t][0], "Before", TODAY if t == "today" else YESTERDAY)
            put_letters(runs[t][1].save, 90 if t == "crowd" else 5, {40: old} if t == "crowd" else {1: old, 3: old})
    for c in everyone:
        c.begin()
    struck, end = set(), time.time() + 300
    try:
        while time.time() < end and any(c.process.poll() is None for t, copies in runs.items() for c in copies if c.who == "a" or t not in struck):
            for t in ("killed", "frozen"):
                if t in runs and t not in struck and runs[t][1].linked():
                    struck.add(t)
                    runs[t][1].process.send_signal(signal.SIGKILL if t == "killed" else signal.SIGSTOP)
            time.sleep(0.01)
    finally:
        late = {id(c) for t, copies in runs.items() for c in copies if c.process.poll() is None and not (c.who == "b" and t in struck)}
        for c in everyone:
            if c.process.poll() is None:
                c.process.kill()
            c.process.wait()
    failed = 0
    for t, copies in runs.items():
        problems = []
        for c in copies:
            other = next((o for o in copies if o is not c), None)
            if c.who == "b" and t in struck:
                continue
            letters = c.letters()
            good = [is_from(letter, other) for letter in letters] if other else []
            print("%-7s %s: %s, letters: %s" % (t, c.who, "HUNG" if id(c) in late else "exit %d" % c.process.returncode,
                                                "; ".join("%s: %s" % (x["name"], x["message"]) for x in letters) or "none"))
            if id(c) in late or c.process.returncode != 0:
                problems.append("%s did not end well" % c.who)
            if t in NOTES and c.who == "b":
                if not (c.letters() == c.before if t == "today" else renewed(c, 40 if t == "crowd" else 3, other, TODAY)):
                    problems.append("b's letters are not as they should be")
            elif t in ("plain", "loss") + NOTES and good != [True]:
                problems.append("%s has not the other's letter" % c.who)
            if t in ("killed", "frozen") and (len(letters) > 1 or not all(good)):
                problems.append("%s has a wrong letter" % c.who)
            if t == "alone" and letters:
                problems.append("a letter from nobody")
            if b"off the local network" not in c.log.read_bytes():
                problems.append("%s kept the network" % c.who)
        if t in ("killed", "frozen") and t not in struck:
            problems.append("they never met")
        print("%-7s %s" % (t, "FAILED: " + ", ".join(problems) if problems else "ok"))
        failed |= bool(problems)
    return failed


if __name__ == "__main__":
    sys.exit(main())
