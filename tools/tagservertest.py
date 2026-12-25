#!/usr/bin/env python3
"""The Tag Mode server as it runs, and players over real sockets, all on this machine (docs/port/avatar_sector.md "Over the internet").

    tools/container.sh run python3 tools/tagservertest.py                                   # about a minute
    tools/container.sh run python3 tools/tagservertest.py --rom <rom.nds> --save build/saves/awakening.sav   # and the game itself, five more

First players without the game (build/linux/post_peer), the server's and their clocks sped up, each trial on a port of its own:
  two      two players at once: each has the other's card
  later    one leaves a card and goes; the server is stopped and started; the other comes and has it
  bad      20 packets in a hundred lost, the others up to 150 ms late and so out of order
  killed   the server is killed in the middle and started again: the players find it again and go on
  password a wrong one: nothing gets in
  full     three players for two places: the third is told
  twenty   twenty players: everybody has everybody's card
  names    the server found by a name (localhost); a name there is not
  forget   a player's card is deleted at their wish, and by the host's order
With --rom, copies of the game, headless on the real clock, with tag_wifi off, so that only the server can bring them together:
  mail     one goes through Tag Mode and ends; then the other does: its save must hold the first one's letter
  both     two at once, on a bad line: each has the other's letter
  beside   two at once with tag_wifi on as well: one letter each, not two
  gone     no server at all: Tag Mode as ever, no letter, a save
Logs, pictures and saves go to --out (game data: under build/). Standard library only; nothing leaves this machine."""
import argparse
import heapq
import os
import random
import select
import signal
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import savedit  # noqa: E402
import tagtest  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SERVER = ROOT / "server/khrevita_tag_server.py"
PASSWORD = "a test's password"
SPEED = 20  # the server's clock in the trials without the game; a player's 60 VBlanks a second likewise


class Line(threading.Thread):
    """A bad line to the server: packets lost, late, out of order. Each player has a socket of its own toward the server, as behind a router."""

    def __init__(self, to, loss, late):
        super().__init__(daemon=True)
        self.to, self.loss, self.late = ("127.0.0.1", to), loss, late
        self.near = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.near.bind(("127.0.0.1", 0))
        self.port = self.near.getsockname()[1]
        self.dice, self.carried, self.lost = random.Random(3), 0, 0
        self.start()

    def run(self):
        far, whose, waiting, n = {}, {}, [], 0
        while True:
            wait = max(0, waiting[0][0] - time.monotonic()) if waiting else 1
            for s in select.select([self.near, *whose], [], [], wait)[0]:
                try:
                    data, address = s.recvfrom(2048)
                except OSError:
                    continue
                if s is self.near:
                    if address not in far:
                        far[address] = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                        far[address].bind(("127.0.0.1", 0))
                        whose[far[address]] = address
                    out, to = far[address], self.to
                else:
                    out, to = self.near, whose[s]
                self.carried += 1
                if self.dice.random() < self.loss:
                    self.lost += 1
                    continue
                n += 1
                heapq.heappush(waiting, (time.monotonic() + self.dice.random() * self.late, n, out, data, to))
            while waiting and waiting[0][0] <= time.monotonic():
                _, _, out, data, to = heapq.heappop(waiting)
                try:
                    out.sendto(data, to)
                except OSError:
                    pass


class Server:
    running = []  # all that were started, so that none outlives the test

    def __init__(self, a, name, speed=SPEED, **settings):
        self.dir, self.speed = a.out / name, speed
        self.dir.mkdir(parents=True, exist_ok=True)
        for old in self.dir.glob("khrevita_tag_server.*"):
            old.unlink()
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", 0))
        self.port = s.getsockname()[1]
        s.close()
        settings = dict(dict(password=PASSWORD, port=self.port, new_an_hour=1000), **settings)
        (self.dir / "khrevita_tag_server.ini").write_text("[server]\n" + "".join("%s = %s\n" % i for i in settings.items()))
        self.log = (self.dir / "server.txt").open("wb")
        self.start()

    def start(self):
        self.process = subprocess.Popen([sys.executable, str(SERVER), "--dir", str(self.dir), "--bind", "127.0.0.1", "--test-speed", str(self.speed)],
                                        stdout=self.log, stderr=self.log, stdin=subprocess.DEVNULL)
        Server.running.append(self.process)
        while "listening" not in self.said() and self.process.poll() is None:
            time.sleep(0.05)

    def stop(self, how=signal.SIGTERM):
        self.process.send_signal(how)
        self.process.wait()

    def said(self):
        return (self.dir / "server.txt").read_text()

    def tell(self, *words):
        return subprocess.run([sys.executable, str(SERVER), "--dir", str(self.dir), *words], capture_output=True, text=True, check=True).stdout


class Peers:
    """Players first..first+n-1 for so many seconds."""

    def __init__(self, a, port, first, n, seconds, password=PASSWORD, host="127.0.0.1", more=(), known=""):
        self.process = subprocess.Popen([a.peer, "%s:%d" % (host, port), password, str(first), str(n), str(seconds), str(60 * SPEED), *more],
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, stdin=subprocess.DEVNULL,
                                        env=dict(os.environ, **({"POST_PEER_KNOWN": known} if known else {})))

    def end(self):
        out = self.process.communicate()[0]
        lines = [line.split() for line in out.splitlines()]
        self.met = sorted((int(x[0]), int(x[2])) for x in lines if x[1:2] == ["met"])
        self.stations = {x[3] for x in lines if x[1:2] == ["met"]}
        self.troubles = {int(x[3]) for x in lines if x[1:2] == ["state"]}
        self.forgotten = sum(x[1:] == ["forgotten"] for x in lines)
        self.keys = {x[2] for x in lines if x[1:2] == ["key"]}
        self.on = sum(x[1:3] == ["state", "6"] for x in lines)
        self.code = self.process.returncode
        return self


def everybody(first, n):
    return [(i, j) for i in range(first, first + n) for j in range(first, first + n) if i != j]


def two(a):
    s = Server(a, "two")
    p = Peers(a, s.port, 0, 2, 5).end()
    s.stop()
    return p.met == everybody(0, 2) and s.said().count(" left") == 2 and PASSWORD not in s.said() and "N00" not in s.said()


def later(a):
    s = Server(a, "later")
    first = Peers(a, s.port, 1, 1, 2).end()
    s.stop()
    s.start()
    second = Peers(a, s.port, 2, 1, 2).end()
    s.stop()
    return first.met == [] and second.met == [(2, 1)]


def bad(a):
    s = Server(a, "bad", speed=1)
    line = Line(s.port, 0.2, 0.15)
    a_line = subprocess.Popen([a.peer, "127.0.0.1:%d" % line.port, PASSWORD, "0", "2", "40", "60"], stdout=subprocess.PIPE, text=True)
    out = a_line.communicate()[0]
    s.stop()
    print("         bad line: %d packets, %d lost" % (line.carried, line.lost))
    return sorted(x.split()[:3] for x in out.splitlines() if " met " in x) == [["0", "met", "1"], ["1", "met", "0"]]


def killed(a):
    s = Server(a, "killed")
    p = Peers(a, s.port, 0, 4, 25)
    time.sleep(6)
    s.stop(signal.SIGKILL)
    time.sleep(3)
    s.start()
    p.end()
    s.stop()
    # (what the server had not written yet may be handed out once more; the game passes over a letter it has)
    return sorted(set(p.met)) == everybody(0, 4) and 3 in p.troubles and p.on >= 8


def password(a):
    s = Server(a, "password")
    p = Peers(a, s.port, 0, 2, 5, password="another password").end()
    s.stop()
    return p.met == [] and p.on == 0 and p.troubles == {0, 4} and "is here" not in s.said() and "another" not in s.said()


def another(a):
    """The server's lasting key: the same after a new password, and a game that knows it tells another server nothing."""
    s = Server(a, "another")
    first = Peers(a, s.port, 0, 2, 3).end()
    s.stop()
    ini = s.dir / "khrevita_tag_server.ini"
    ini.write_text(ini.read_text().replace(PASSWORD, "walnut-harbour-kite"))
    s.start()
    key = "".join(first.keys)
    again = Peers(a, s.port, 0, 1, 3, password="walnut-harbour-kite", known=key).end()
    s.stop()
    (s.dir / "khrevita_tag_server.key").unlink()
    s.start()
    refused = Peers(a, s.port, 0, 1, 5, password="walnut-harbour-kite", known=key).end()
    before = s.said().split("made a new one")[-1]
    new = Peers(a, s.port, 0, 1, 3, password="walnut-harbour-kite").end()
    s.stop()
    return (len(first.keys) == 1 and len(key) == 64 and again.on == 1 and not again.keys and refused.on == 0 and 7 in refused.troubles and "is here" not in before
            and new.on == 1 and new.keys and new.keys != first.keys)


def full(a):
    s = Server(a, "full", players=2)
    p = Peers(a, s.port, 0, 2, 4)
    time.sleep(1)
    third = Peers(a, s.port, 2, 1, 2).end()
    p.end()
    s.stop()
    return p.met == everybody(0, 2) and third.met == [] and 5 in third.troubles and "is full" in s.said()


def twenty(a):
    s = Server(a, "twenty")
    p = Peers(a, s.port, 0, 20, 75).end()
    s.stop()
    print("         twenty: %d of 380 meetings, %d stations" % (len(p.met), len(p.stations)))
    return p.met == everybody(0, 20) and len(p.stations) == 20


def names(a):
    s = Server(a, "names")
    p = Peers(a, s.port, 0, 2, 5, host="localhost").end()
    s.stop()
    none = Peers(a, s.port, 0, 1, 5, host="no-such-name.invalid").end()
    return p.met == everybody(0, 2) and none.met == [] and none.troubles == {0, 2}


def forget(a):
    s = Server(a, "forget")
    Peers(a, s.port, 0, 3, 5).end()
    gone = Peers(a, s.port, 0, 1, 2, more=["forget"]).end()
    s.stop()
    s.start()
    listed = [x.split() for x in s.tell("list").splitlines()[1:]]
    s.tell("block", "n001")
    time.sleep(2.5)
    after = Peers(a, s.port, 1, 1, 2).end()
    s.stop()
    left = s.tell("list")
    return (gone.forgotten == 1 and gone.on == 1 and sorted(x[0] for x in listed) == ["N001", "N002"] and after.on == 0 and 6 in after.troubles
            and "N002" in left and any("N001" in x and "(you blocked them)" in x for x in left.splitlines()))


# --- the game itself ----------------------------------------------------------------------------------------------------------


def copy(a, trial, number, who, port, loss=0, wifi=0, script="tag1.txt"):
    more = dict(KHR_SET_TAG_ONLINE="1", KHR_SET_TAG_SERVER="127.0.0.1:%d" % port, KHR_SET_TAG_PASSWORD=PASSWORD, KHR_SET_TAG_KEY=("0" + who) * 16)
    return tagtest.Copy(a, trial, number, who, wifi=wifi, loss=loss, script=script, more=more)


def ended(c):
    try:
        c.process.wait(300)
    except subprocess.TimeoutExpired:
        c.process.kill()
        c.process.wait()
        return False
    return c.process.returncode == 0


def has(c, others):
    letters = c.letters()
    print("         %s has: %s" % (c.who, "; ".join("%s: %s" % (x["name"], x["message"]) for x in letters) or "none"))
    return len(letters) == len(others) and all(any(tagtest.is_from(x, o) for x in letters) for o in others)


def mail(a):
    s = Server(a, "mail", speed=1)
    first = copy(a, "mail", 0, "a", s.port)
    ok = ended(first)
    s.stop()
    s.start()
    second = copy(a, "mail", 0, "b", s.port, script="tag2.txt")
    ok &= ended(second)
    s.stop()
    return ok & has(first, []) & has(second, [first]) and s.said().count(" left") == 2


def both(a):
    s = Server(a, "both", speed=1)
    line = Line(s.port, 0.1, 0.1)
    pair = [copy(a, "both", 1, w, line.port, loss=10) for w in "ab"]
    ok = all([ended(c) for c in pair])
    s.stop()
    return ok & has(pair[0], pair[1:]) & has(pair[1], pair[:1])


def beside(a):
    s = Server(a, "beside", speed=1)
    pair = [copy(a, "beside", 2, w, s.port, wifi=1) for w in "ab"]
    ok = all([ended(c) for c in pair])
    s.stop()
    return ok & has(pair[0], pair[1:]) & has(pair[1], pair[:1])


def gone(a):
    c = copy(a, "gone", 3, "a", 9)
    return ended(c) & has(c, []) and b"did not answer" in c.log.read_bytes()


QUICK = [two, later, bad, killed, password, another, full, twenty, names, forget]
GAME = [mail, both, beside, gone]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--peer", default=str(ROOT / "build/linux/post_peer"))
    ap.add_argument("--rom")
    ap.add_argument("--save", type=Path, help="a save with slot 1 in use")
    ap.add_argument("--binary", default="build/linux/khrevita")
    ap.add_argument("--out", type=Path, default=ROOT / "build/tagservertest")
    ap.add_argument("--trials", nargs="+", choices=[t.__name__ for t in QUICK + GAME])
    a = ap.parse_args()
    a.out, a.port = a.out.resolve(), 27400
    trials = [t for t in QUICK + (GAME if a.rom else []) if not a.trials or t.__name__ in a.trials]
    results = {}

    def attempt(t):
        try:
            results[t.__name__] = bool(t(a))
        except Exception as e:  # noqa: BLE001 (a trial that breaks has failed; the others go on)
            print("%s: %s: %s" % (t.__name__, type(e).__name__, e))
            results[t.__name__] = False

    try:
        for group in (QUICK, GAME):
            threads = [threading.Thread(target=attempt, args=(t,), daemon=True) for t in group if t in trials]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
    finally:
        for p in Server.running:
            if p.poll() is None:
                p.kill()
    for t in trials:
        print("%-8s %s" % (t.__name__, "ok" if results[t.__name__] else "FAILED"))
    return 0 if all(results.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
