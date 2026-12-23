#!/usr/bin/env python3
"""Clear system sector floors by looking and deciding, and write down what was pressed (docs/port/input_scripts.md
"Live sessions").

    tools/container.sh run python3 tools/floorbot.py --save SAVE --include LEAD.txt --from FRAME --out FLOOR.txt
        [--floors N] [--cheat god,strong] [--dump-dir DIR] [--save-out SAVE]

Plays SAVE from the lead-in script (its last step ends before --from, with Sora on a floor) as a live session
(KHR_LIVE): room by room it walks into the spawn groups' radii, fights what appears, takes the open doors to the rooms
not seen yet, and goes back to the terminal when every group is done. The holds it chose are written to --out as an
ordinary input script. Must run where the game runs (the container)."""
import argparse
import collections
import heapq
import math
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import khrun  # noqa: E402
from walk import G, Levels, read_walls  # noqa: E402
from sneak import keys_for  # noqa: E402

JUMP = 3.1       # the highest step up a jump with a ledge grab takes (tools/walk.py)
BOUNCE = 7.2     # ... and one off a bounce blox
GAP = 7          # the widest gap a running jump crosses, in cells of half a unit
REACH = 2.2      # Sora's attacks


class Room(Levels):
    """The levels of a room, without the steps that failed too often."""

    def __init__(self, heights, walls, bad, pads):
        super().__init__(heights, walls, JUMP)
        self.bad = bad
        self.pads = pads         # bounce blox: (x, z) of their middles
        self.pad_cells = {c for c in heights for x, z in pads if abs(c[0] * G - x) <= 0.8 and abs(c[1] * G - z) <= 0.8}

    def moves(self, c):
        """[(cost, next cell, (direction, kind, cells))] from a cell: a step, a jump up, a jump over a gap."""
        out = []
        h = self.h.get(c, -1)
        edge = 60 * any(self.h.get((c[0] + a, c[1] + b), -1) < h - 1.2 for a in (-1, 0, 1) for b in (-1, 0, 1))
        for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            n = (c[0] + d[0], c[1] + d[1])
            kind = self.step(c, n)
            hn = self.h.get(n, -1)
            if n in self.pad_cells and c not in self.pad_cells and hn > h + 0.4:
                kind = None         # its side throws him back: only a jump from further off lands on it
            if kind and self.bad[c, n] < 2:
                out.append((100 + edge + (250 if kind == "jump" else 0) + (150 if hn < h - 1.2 else 0), n, (d, kind, 1)))
            if hn < h - 1.2 or hn < 0:
                for k in range(2, GAP + 1):
                    far = (c[0] + d[0] * k, c[1] + d[1] * k)
                    hf = self.h.get(far, -1)
                    if hf > h + 1.0:
                        break
                    if hf >= h - 0.6:
                        # land a cell in from the edge
                        inner = (far[0] + d[0], far[1] + d[1])
                        if abs(self.h.get(inner, -1) - hf) < 0.4 and self.bad[c, inner] < 2 and hf >= 0:
                            out.append((350 + 100 * k, inner, (d, "gap", k + 1)))
                        break
            if c not in self.pad_cells:
                for k in (4, 5):
                    far = (c[0] + d[0] * k, c[1] + d[1] * k)
                    if far in self.pad_cells and 0.4 < self.h[far] - h <= 2.2 and self.bad[c, far] < 3 and all(
                            abs(self.h.get((c[0] + d[0] * i, c[1] + d[1] * i), -9) - h) < 0.4 for i in (1, 2)):
                        out.append((500, far, (d, "hop", k)))
                        break
            if any(abs(c[0] * G - x) < 0.6 and abs(c[1] * G - z) < 0.6 for x, z in self.pads):
                for k in range(1, 6):
                    far = (c[0] + d[0] * k, c[1] + d[1] * k)
                    hf = self.h.get(far, -1)
                    if hf > h + BOUNCE:
                        break
                    if hf > h + JUMP - 0.6 and self.bad[c, far] < 3:
                        out.append((900 + 50 * k, far, (d, "bounce", k)))
                        break
        return out


def plan(room, start, goal):
    """The moves from a cell to another, cheapest first in frames and turns, or None."""
    best, prev = {(start, None): 0}, {(start, None): None}
    pq = [(0, 0, (start, None))]
    n = 0
    memo = {}
    while pq:
        cost, _, st = heapq.heappop(pq)
        if best[st] != cost:
            continue
        cell, last = st
        if cell == goal:
            moves = []
            while prev[st]:
                st, mv = prev[st]
                moves.append(mv)
            return moves[::-1]
        if cell not in memo:
            memo[cell] = room.moves(cell)
        for c, nxt, mv in memo[cell]:
            ns = (nxt, mv[0])
            cst = cost + c + (0 if mv[0] == last else 30)
            if cst < best.get(ns, 1e18):
                best[ns], prev[ns] = cst, (st, mv)
                n += 1
                heapq.heappush(pq, (cst, n, ns))
    return None


class GameOver(Exception):
    pass


class Session:
    """The game with its stdin and stderr in hand."""

    def __init__(self, args, work):
        self.steps = []          # (first frame, frames, keys)
        self.args = args
        self.log = open(work / "log.txt", "w")
        env = dict(os.environ, KHR_HEADLESS="1", KHR_LIVE="1", KHR_SAVE=str(work / "run.sav"),
                   KHR_INPUT="@" + str(Path(args.include).resolve()), KHR_DUMP_DIR=str(args.dump_dir or work),
                   KHR_TRACE_FOBJ="1", KHR_TRACE_HITS="1", KHR_TRACE_HP="1")
        env.update(khrun.script_env(args.include))
        if args.cheat:
            env["KHR_CHEAT"] = args.cheat
        self.proc = subprocess.Popen([str(khrun.REPO / args.binary), str(khrun.rom_path())], cwd=khrun.REPO, env=env,
                                     stdin=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace",
                                     bufsize=1 << 20)
        self.frame = 0
        self.wait()

    def wait(self):
        lines = []
        while True:
            line = self.proc.stderr.readline()
            if not line:
                raise GameOver("the game stopped at frame %d (exit %s)" % (self.frame, self.proc.wait()))
            if line.startswith("LIVE "):
                self.frame = int(line.split()[1])
                return lines
            if not line.startswith(("FLR", "MFC")):
                self.log.write(line)
            lines.append(line.rstrip("\n"))

    def ask(self, command):
        try:
            self.proc.stdin.write(command + "\n")
            self.proc.stdin.flush()
        except OSError:
            pass    # it stopped: wait() says so
        return self.wait()

    def hold(self, n, keys="-"):
        if keys != "-":
            self.steps.append((self.frame, n, keys))
        return self.ask("hold %d %s" % (n, keys))

    def quit(self):
        try:
            self.proc.stdin.write("quit\n")
            self.proc.stdin.flush()
        except OSError:
            pass
        self.proc.wait()
        self.log.close()

    def script(self):
        """The holds as script lines, neighbours with the same keys joined."""
        out = []
        for f, n, k in self.steps:
            if out and out[-1][2] == k and out[-1][0] + out[-1][1] == f:
                out[-1][1] += n
            else:
                out.append([f, n, k])
        return ["%d-%d %s" % (f, f + n - 1, k) for f, n, k in out]


class Look:
    """What a "state" command says."""

    def __init__(self, lines):
        self.pos = self.up = None
        self.enemies, self.groups, self.objects, self.pads = [], [], [], []
        self.done = self.total = self.level = 0
        self.room = self.terminal = -1
        self.boss = False
        self.bugs = []           # the rooms with bug baddies left
        for line in lines:
            p = line.split()
            if not p:
                continue
            if p[0] == "POS":
                self.pos = tuple(map(float, p[2:5]))
                if len(p) > 7:
                    self.up = (float(p[6]), float(p[7]))
            elif p[0] == "TGT" and p[10] == "0":      # a locked one is a shot
                self.enemies.append(tuple(map(float, p[2:5])))
                self.boss = self.boss or p[8] == "1"
            elif p[0] == "FOB" and p[6] == "7" and p[10] != "6":     # a bounce blox, not a broken one
                self.pads.append((float(p[13]), float(p[15])))
            elif p[0] == "SEC":
                self.done, self.total = map(int, p[2].split("/"))
                self.level = int(p[4].split("/")[0])
                self.room, self.terminal = int(p[6]), int(p[8])
                self.bugs = [i for i in range(6) if p[10 + i] != "0"]
            elif p[0] == "SPW":
                at = p.index("at")
                self.groups.append({"id": int(p[1]), "state": int(p[3]), "live": int(p[9]),
                                    "at": tuple(map(float, p[at + 1:at + 4])), "r": float(p[at + 5].split("/")[0])})
            elif p[0] == "OBJ":
                self.objects.append((int(p[3]), tuple(map(float, p[4:7]))))


class Doors:
    """The open gates of a room (MSH and FCE lines): {next room: (face centre, normal)}."""

    def __init__(self):
        self.names, self.faces, self.frame = {}, [], None

    def read(self, lines):
        for line in lines:
            p = line.split()
            if line.startswith("MSH frame"):
                self.names, self.faces, self.frame = {}, [], int(p[2])
            elif line.startswith("MSH "):
                k = p.index("kinds")
                self.names[int(p[1])] = (bytes(int(b, 16) for b in p[3:15]).split(b"\0")[0].decode("latin1"),
                                         [int(b, 16) for b in p[k + 1:k + 5]],
                                         [int(b, 16) for b in p[k + 6:k + 10]] if len(p) > k + 6 else None)
            elif line.startswith("FCE "):
                self.faces.append(([int(b, 16) for b in p[1:5]], tuple(map(float, p[6:9])), tuple(map(float, p[10:12]))))

    def open(self):
        out = {}
        for ids, centre, normal in self.faces:
            name = self.names.get(ids[0])
            if name and name[2] and 1 in name[1]:
                out[name[2][3]] = (centre, normal)
        return out


class Bot:
    out = None

    def __init__(self, s, args):
        self.s, self.args = s, args
        self.doors = Doors()
        self.walls = []
        self.rooms = {}          # room index -> its spawn groups' ids
        self.warps = 0
        self.bad = collections.Counter()   # (cell, next cell) -> times the step did not come off
        self.look()

    def say(self, *what):
        print("%6d" % self.s.frame, *what, file=self.out or sys.stderr, flush=True)

    def look(self, mesh=False):
        lines = self.s.ask("state mesh" if mesh else "state")
        self.doors.read(lines)
        if mesh:
            self.walls = read_walls("\n".join(lines))
        self.now = Look(lines)
        return self.now

    def levels(self):
        """The floors now (blox move): the highest under y 20 in each cell of the room. A ray looks 14 down."""
        b = self.args.box
        x, z = getattr(self.args, "mid", (0, 0))        # a room too long for one look: the part round here
        h = {}
        for y in (13.9, 20):
            for line in self.s.ask("probe %g %g %g %g %g %g" % (x - b, x + b, z - b, z + b, y, G)):
                if line.startswith("FLR "):
                    p = line.split()
                    c = (round(float(p[1]) / G), round(float(p[2]) / G))
                    h[c] = max(h.get(c, -1), float(p[3]))
        return Room(h, self.walls, self.bad, self.now.pads)

    def key(self, dx, dz):
        """The pad direction (eight ways) nearest to a ground direction."""
        ux, uz = self.now.up or (0, -1)
        n = math.hypot(dx, dz) or 1
        fwd, right = (dx * ux + dz * uz) / n, (-dx * uz + dz * ux) / n
        keys = []
        if abs(fwd) > 0.38:
            keys.append("UP" if fwd > 0 else "DOWN")
        if abs(right) > 0.38:
            keys.append("RIGHT" if right > 0 else "LEFT")
        return "+".join(keys)

    def step(self, moves):
        """Play the straight run at the head of a plan, at most eight cells; a jump ends it."""
        x, y, z = self.now.pos
        d, kind, cells = moves[0]
        k = keys_for(self.now.up).get(d) or self.key(*d)
        n = 0
        while n < len(moves) and n < 8 and moves[n][0] == d and moves[n][1] == "walk":
            n += 1
        if n:
            self.s.hold(n * 5, k)
            return
        c = (round(x / G), round(z / G))
        end = (c[0] + d[0] * cells, c[1] + d[1] * cells)
        top = self.lv.h.get(end, 0)
        want = (end[0] * G - x) * d[0] + (end[1] * G - z) * d[1]   # how far along the direction
        self.s.hold(3, k)
        last = None
        if kind == "bounce":
            self.s.hold(12)             # the blox throws him up by itself; B on the way adds his own jump
            self.s.hold(8, "B")
        for t in range(40 if kind == "bounce" else 24):
            self.look()
            if not self.now.pos:
                return
            nx, ny, nz = self.now.pos
            far = (nx - x) * d[0] + (nz - z) * d[1]
            if far >= want - 0.15 and ny >= top - 0.4 or (t > 12 and ny < min(y, top) - 0.8):
                break
            if t > 7 and (nx, ny, nz) == last and ny > y + 0.4 and ny < top - 0.2:
                self.s.hold(6)          # hanging from the edge: the camera faces the wall now, UP climbs
                self.s.hold(30, "UP")
                self.s.hold(8)
                return
            last = (nx, ny, nz)
            self.s.hold(4, k + "+B" if t < 5 else k if far < want else "-")
        self.s.hold(10)

    def walk(self, target, near=0.6, stop=None, limit=60):
        """Walk to within `near` of a cell with a floor; stop() ends it early. False: no way."""
        want = None
        fresh = 0
        for turn in range(limit):
            self.look()
            if self.now.pos is None:
                return True
            x, y, z = self.now.pos
            cell = (round(x / G), round(z / G))
            if want:
                # the run just played: where it ended against where it should have
                start, first, end = want
                if cell == start or (first[1] != "walk" and y < end[1] - 0.6):
                    self.bad[start, first[0]] += 1
                    fresh = 0
                want = None
            if math.hypot(x - target[0], z - target[2]) <= near and abs(y - target[1]) < 1.5:
                return True
            if stop and stop():
                return True
            if self.near(3.5) and self.fight(limit=12, r=3.5):
                continue
            if fresh <= 0:
                self.lv, fresh = self.levels(), 3      # blox move, but a look at them is slow
            fresh -= 1
            if self.lv.h.get(cell, -1) > y + 1.5 and turn < limit - 1:
                # under something: the map shows its top. Out to the nearest floor of his own height, by turns of side
                out = sorted((math.dist((cx, cz), cell), cx, cz) for (cx, cz), h in self.lv.h.items() if abs(h - y) < 0.4)
                out = [c for c in out if c[0] < 14][::7] or [(0, *cell)]
                _, cx, cz = out[turn % len(out)]
                self.s.hold(15, self.key(cx * G - x, cz * G - z) or "DOWN")
                continue
            goal = (round(target[0] / G), round(target[2] / G))
            for a, b in sorted(((a, b) for a in (0, 1, -1) for b in (0, 1, -1)), key=lambda p: abs(p[0]) + abs(p[1])):
                moves = plan(self.lv, (cell[0] + a, cell[1] + b), goal)
                if moves:
                    break
            if not moves:
                return False
            (dx, dz), kind, k = moves[0]
            head = (cell[0] + dx * k, cell[1] + dz * k)
            want = (cell, (head, kind), (head, self.lv.h.get(head, 0)))
            self.step(moves)
        return False

    def goto(self, target, near=0.6, stop=None, limit=60):
        """walk(), and with --warp a jump through the air when there is no way."""
        self.bad.clear()
        if self.walk(target, near, stop, limit):
            return True
        if not self.args.warp or self.now.pos is None:
            return False
        h = self.levels().h
        if not any(v >= 0 for v in h.values()):
            return False
        cell = min((c for c in h if h[c] >= 0), key=lambda c: (abs(h[c] - target[1]) > 1.0) * 100 + math.dist(
            (c[0] * G, c[1] * G), (target[0], target[2])))
        self.warps += 1
        self.say("  warp to %s" % ((cell[0] * G, h[cell], cell[1] * G),))
        self.s.ask("warp %g %g %g" % (cell[0] * G, h[cell] + 0.1, cell[1] * G))
        self.s.hold(30)
        self.look()
        return True

    def near(self, r=9.0, dy=3.0):
        x, y, z = self.now.pos
        e = [(math.dist((x, z), (a, c)), (a, b, c)) for a, b, c in self.now.enemies if abs(b - y) < dy]
        e = [p for p in e if p[0] < r]
        return min(e) if e else None

    def fight(self, limit=60, r=9.0, dy=3.0):
        """Attack what is near until nothing is. False: nothing was."""
        done = False
        for _ in range(limit):
            self.look()
            if self.now.pos is None:
                return True
            e = self.near(r, dy)
            if not e:
                return done
            done = True
            d, at = e
            k = self.key(at[0] - self.now.pos[0], at[2] - self.now.pos[2])
            if d > REACH:
                self.s.hold(min(20, max(4, int((d - REACH + 0.5) * 10))), k)
            else:
                self.s.hold(3, k)
                for _ in range(3):
                    self.s.hold(4, "A")
                    self.s.hold(10)
        return done

    def met(self):
        """The floor's bug baddies are beaten: the terminal is open."""
        return self.now.total > 0 and self.now.done >= self.now.total

    def groups_left(self):
        """This room's spawn groups that are not done (the list grows by a room's groups as it is entered)."""
        others = [ids for r, ids in self.rooms.items() if r != self.now.room]
        mine = self.rooms[self.now.room] = [g["id"] for g in self.now.groups if not any(g["id"] in o for o in others)]
        return [g for g in self.now.groups if g["state"] != 7 and g["id"] in mine]

    def spots(self, g):
        """Cells with a floor in a group's radius, nearest its middle first."""
        lv = self.levels()
        x, y, z = g["at"]
        out = []
        for (cx, cz), h in lv.h.items():
            if h < 0:
                continue
            d = math.dist((cx * G, h, cz * G), (x, y, z))
            if d < g["r"] - 0.7:
                out.append((abs(h - y) + d, (cx * G, h, cz * G)))
        return [p for _, p in sorted(out)][::6][:12]

    def clear_room(self):
        """Every spawn group of the room, nearest first. The ones there is no way to are left."""
        self.look(mesh=True)
        skipped = set()
        rounds = 0
        tries = collections.Counter()
        while True:
            self.look()
            left = [g for g in self.groups_left() if g["id"] not in skipped]
            if self.met():
                break
            if not left or self.now.boss:
                # a boss floor's enemy is no spawn group's
                rounds += 1
                if self.now.room not in self.now.bugs or rounds > 150:
                    break
                if not self.fight(r=14.0, dy=20.0):
                    if self.now.enemies:
                        self.goto(min(self.now.enemies, key=lambda e: math.dist(e, self.now.pos)), near=1.5, limit=6)
                    self.s.hold(30)
                continue
            x, y, z = self.now.pos
            g = min(left, key=lambda g: math.dist((x, y, z), g["at"]))
            tries[g["id"]] += 1
            self.say("group %d at %s, state %d live %d, %d enemies" % (g["id"], g["at"], g["state"], g["live"],
                                                                      len(self.now.enemies)))

            def woken(i=g["id"]):
                return any(q["id"] == i and (q["state"] == 7 or q["live"]) for q in self.now.groups)
            if not woken():
                if not any(self.goto(p, stop=woken) for p in self.spots(g)[:4]):
                    self.say("  no way")
                    skipped.add(g["id"])
                    continue
            for _ in range(8):
                if not self.fight():
                    self.s.hold(15)
                    self.look()
                    if self.now.enemies:
                        x, y, z = self.now.pos
                        e = min(self.now.enemies, key=lambda e: math.dist(e, (x, y, z)))
                        self.goto(e, near=1.5, limit=6)
                if not any(q["id"] == g["id"] and q["state"] != 7 for q in self.now.groups):
                    break
            if tries[g["id"]] > 4:
                skipped.add(g["id"])
        return skipped

    def take_door(self, room):
        centre, normal = self.doors.open()[room]
        lv = self.levels()
        cells = [(math.dist((cx * G, cz * G), (centre[0] + normal[0], centre[2] + normal[1])), (cx * G, h, cz * G))
                 for (cx, cz), h in lv.h.items() if h >= 0 and abs(h - (centre[1] - 1.3)) < 1.2]
        before = self.doors.frame
        for _, p in sorted(cells)[:4]:
            if not self.goto(p):
                continue
            for _ in range(12):
                self.look()
                if self.doors.frame != before:
                    break
                x, y, z = self.now.pos
                self.s.hold(10, self.key(centre[0] - normal[0] * 2 - x, centre[2] - normal[1] * 2 - z))
            for _ in range(60):
                self.look()
                if self.doors.frame != before and self.now.pos:
                    self.s.hold(60)
                    self.bad.clear()
                    self.look(mesh=True)
                    return True
                self.s.hold(20)
        return False

    def dump(self):
        if self.args.dump_dir:
            self.s.ask("dump")

    def floor(self):
        """Beat a floor's bug baddies, room by room, and walk to the open terminal. The rooms are learnt as a graph:
        room index -> {door: the room it led to, None before it is taken}."""
        graph, seen, closed = {}, set(), set()

        def way(wanted):
            """The first door on the shortest known way to a room that wanted() likes, or None."""
            queue, came = collections.deque([here]), {here: None}
            while queue:
                r = queue.popleft()
                if wanted(r):
                    door = None
                    while came[r]:
                        r, door = came[r]
                    return door
                for door, to in graph.get(r, {}).items():
                    if to is not None and to not in came and (r, door) not in closed:
                        came[to] = (r, door)
                        queue.append(to)
            return None

        for _ in range(60):
            self.look(mesh=True)
            here = self.now.room
            opened = self.doors.open()
            for door in opened:
                graph.setdefault(here, {}).setdefault(door, None)
            self.dump()
            if here in self.now.bugs and here not in seen and not self.met():
                seen.add(here)
                self.say("room %d, enemies %d/%d, terminal in room %d" % (here, self.now.done, self.now.total,
                                                                        self.now.terminal))
                skipped = self.clear_room()
                self.look()
                self.say("room %d left, enemies %d/%d%s" % (here, self.now.done, self.now.total,
                                                          ", groups left %s" % sorted(skipped) if skipped else ""))
                self.dump()
                continue
            if self.met() and here == self.now.terminal:
                break

            def fresh(r):
                return any(to is None and (r, d) not in closed for d, to in graph.get(r, {}).items())
            door = way(lambda r: r == self.now.terminal) if self.met() else \
                way(lambda r: r in self.now.bugs and r not in seen)
            if door is None:
                door = next((d for d, to in graph.get(here, {}).items() if to is None and (here, d) not in closed), None)
            if door is None:
                door = way(fresh)
            if door is None:
                raise GameOver("nowhere left to go (enemies %d/%d)" % (self.now.done, self.now.total))
            if door not in opened or not self.take_door(door):
                self.say("no way through the door to %d" % door)
                closed.add((here, door))
                continue
            self.look()
            graph[here][door] = self.now.room
        else:
            raise GameOver("lost (enemies %d/%d)" % (self.now.done, self.now.total))
        at = min((o for t, o in self.now.objects if t == 1), key=lambda o: math.dist(o, self.now.pos))
        self.say("terminal at %s, from %s" % (at, self.now.pos))
        return self.goto(at, near=1.6) and self.leave(at)

    def leave(self, at):
        """Examine the terminal: "Exit this floor?", Yes."""
        self.dump()
        self.s.hold(5, self.key(at[0] - self.now.pos[0], at[2] - self.now.pos[2]))
        self.s.hold(20)
        self.s.hold(4, "A")
        self.s.hold(90)
        self.dump()
        self.s.hold(4, "UP")
        self.s.hold(16)
        self.s.hold(4, "A")
        self.s.hold(180)
        self.dump()
        return True

    def pick(self, floor):
        """The Avatar Sector's list, its cursor on floor 1: down to a floor, "Begin this floor?", Yes."""
        for _ in range(floor - 1):
            self.s.hold(3, "DOWN")
            self.s.hold(5)
        self.s.hold(30)
        self.dump()
        self.s.hold(4, "A")
        self.s.hold(60)
        self.s.hold(4, "LEFT")
        self.s.hold(30)
        self.s.hold(4, "A")
        self.s.hold(120)

    def enter(self):
        """From the floor's screen ("GO!", or a tenth floor's stakes) into the floor."""
        for _ in range(12):
            self.dump()
            self.s.hold(4, "A")
            for _ in range(8):
                self.s.hold(20)
                self.look()
                if self.now.pos and self.now.room >= 0:
                    self.s.hold(400)
                    self.look()
                    self.rooms = {}
                    self.bad.clear()
                    return
        raise GameOver("the floor did not start")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--save", required=True)
    ap.add_argument("--include", required=True)
    ap.add_argument("--from", dest="start", type=int, required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--save-out")
    ap.add_argument("--cheat", default="god,strong")
    ap.add_argument("--box", type=float, default=27.0)
    ap.add_argument("--warp", action="store_true", help="where there is no way, put Sora there: to see many floors, "
                    "not for a script (--out then does not play the same)")
    ap.add_argument("--dump-dir")
    ap.add_argument("--after", type=int, default=0, help="frames to go on for after the last floor")
    ap.add_argument("--floor", type=int, help="--from is the Avatar Sector's list: start at this floor (it must be open)")
    ap.add_argument("--floors", type=int, default=1, help="how many to clear, one after the other")
    ap.add_argument("--binary", default="build/linux/khrevita")
    args = ap.parse_args(argv)
    khrun.WORK.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="bot_", dir=khrun.WORK))
    shutil.copyfile(args.save, work / "run.sav")
    s = Session(args, work)
    code = 0
    try:
        s.hold(args.start - s.frame)
        s.steps.clear()
        bot = Bot(s, args)
        if args.floor:
            bot.pick(args.floor)
        for n in range(args.floors):
            if args.floor or n:
                bot.enter()
            bot.say("---- floor %d" % bot.now.level)
            ok = bot.floor()
            if not ok:
                bot.say("no way to the terminal")
                break
            bot.say("left the floor%s" % (" with %d warps" % bot.warps if bot.warps else ""))
            bot.warps = 0
            if n + 1 < args.floors:
                s.hold(4, "A")   # Next Floor
                s.hold(120)
        for _ in range(args.after // 100):
            s.hold(100)
            bot.dump()
        s.ask("dump")
        s.hold(2)
        code = 0 if ok else 1
    except GameOver as e:
        print("floorbot: %s" % e, file=sys.stderr)
        code = 1
    finally:
        s.quit()
        Path(args.out).write_text("\n".join(s.script()) + "\n")
        if args.save_out:
            shutil.copyfile(work / "run.sav", args.save_out)
        print("log: %s" % (work / "log.txt"), file=sys.stderr)
    return code


if __name__ == "__main__":
    sys.exit(main())
