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
SHOTS = {"tag1.txt": "3380,3600,5000,7000,8700,8950,9350,9700,10000", "tag2.txt": "3380,3600,5000,7000,8450,8700,9040,9500,10850,11550,11900"}
TRIALS = {"plain": "tag2.txt", "loss": "tag1.txt", "killed": "tag1.txt", "frozen": "tag1.txt", "alone": "tag1.txt"}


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
    def __init__(self, a, trial, number, who, wifi=1, loss=None, script=None, more=None):
        loss = loss if loss is not None else 20 if trial == "loss" else 0
        self.who, self.dir = who, a.out / trial / who
        self.dir.mkdir(parents=True, exist_ok=True)
        self.save = self.dir / "game.sav"
        name, message, changes = PEOPLE[who]
        prepare(a.save, self.save, changes)
        self.parts = bytes(savedit.Save(self.save.read_bytes()).slots[0].data[savedit.MY_PARTS:savedit.MY_PARTS + 16])
        script = script or TRIALS[trial]
        env = dict(os.environ, KHR_HEADLESS="1", KHR_FAST="0", KHR_RTC="2026-12-24T12:00:00", KHR_INPUT="@tools/input/" + script,
                   KHR_DUMP_FRAME=SHOTS[script], KHR_DUMP_DIR=str(self.dir), KHR_SAVE=str(self.save), KHR_SET_TAG_WIFI=str(wifi),
                   KHR_SET_PLAYER_NAME=name, KHR_SET_PLAYER_MESSAGE=message, KHR_TAG_PORT=str(a.port + number),
                   KHR_TAG_LOSS=str(loss), **(more or {}))
        self.log = self.dir / "log.txt"
        self.process = subprocess.Popen([a.binary, a.rom], cwd=ROOT, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                        stderr=self.log.open("wb"))

    def linked(self):
        return any(w in self.log.read_bytes() for w in (b" came (", b"found, joined ("))

    def letters(self):
        slot = savedit.Save(self.save.read_bytes()).slots[0]
        return [slot.record(i) for i in range(slot.state("letters"))]


def is_from(letter, other):
    name, message, _ = PEOPLE[other.who]
    return (letter["name"], letter["message"], letter["parts"]) == (name, message, other.parts)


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
    runs = {t: [Copy(a, t, i, w) for w in ("a" if t == "alone" else "ab")] for i, t in enumerate(a.trials)}
    everyone = [c for copies in runs.values() for c in copies]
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
            if t in ("plain", "loss") and good != [True]:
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
