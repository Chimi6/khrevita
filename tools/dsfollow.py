#!/usr/bin/env python3
"""Playing a port input script on the emulated DS (docs/port/oracle.md). The scripts name the port's frames; a DS
loads for longer, so the script's clock is held or moved on to keep both games at the same place: the port's run gives
a state line per frame (KHR_TRACE_SYNC, port/runtime/khr_synctrace.c) and the same variables are read from the
emulated main RAM."""
import re
import struct
import sys
from collections import namedtuple
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dsoracle  # noqa: E402

STEP_RE = re.compile(r"^\s*(\d+)(?:-(\d+))?(?:/(\d+)(?:\*(\d+))?)?(?:[\s:]+(\S+))?\s*$")
TOUCH_RE = re.compile(r"^TOUCH@(\d+),(\d+)(?:>(\d+),(\d+))?$", re.I)

# US BK9E rev 0 addresses (the decomp's names carry them) and offsets, as in khr_synctrace.c
SCENE_CTL, RANDOM = 0x0205FDEC, 0x020604D8
SESSION, EVENT, PLAYERS, CAMERA = 0x020A0460, 0x020A04E0, 0x020A049C, 0x020C34E0

# AddClampedHealth_020a75ec: "current + delta, not under 0, not over max" becomes "current + max(delta, 0), not over max"
GOD_AT, GOD_WAS = 0x020A75F8, bytes.fromhex("52189a4203dc002a00da0022131c")
GOD_NOW = bytes.fromhex("002900da002152189a4200dc131c")
# ComputeAttackDamage_020ac6cc's end: the damage 50 times, in the end of ITCM (beside dsprobe.py's)
STRONG_AT, STRONG_WAS, STRONG_HOOK = 0x020AC7EA, bytes.fromhex("201c03b0"), 0x01FFFFC0
STRONG_CODE = struct.pack("<6I", 0xE1A00004, 0xE28DD00C, 0xE3500000,  # mov r0, r4; add sp, sp, #12; cmp r0, #0
                          0xC3A0C032, 0xC000009C, 0xE12FFF1E)  # movgt r12, #50; mulgt r0, r12, r0; bx lr
ARENA_LO, ARENA_HI = 0x020D9C20, 0x023E0000

State = namedtuple("State", "scene pending session room phase cursor pos eye target seed hp ticks seed32")


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


class Script:
    """An input script (docs/port/input_scripts.md): the keys and the stylus of a frame."""

    def __init__(self, path):
        self.steps = []
        self._load(Path(path), 0)

    def _load(self, path, offset):
        for line in path.read_text().splitlines():
            line = line.split("#")[0].strip()
            if not line:
                continue
            w = line.split()
            if w[0] == "include":
                inc = Path(w[1])
                self._load(inc if inc.is_absolute() else path.parent / inc, offset + (int(w[2]) if len(w) > 2 else 0))
                continue
            m = STEP_RE.match(line)
            if not m:
                raise ValueError("%s: %s" % (path, line))
            a = int(m.group(1)) + offset
            b = int(m.group(2) or m.group(1)) + offset
            self.steps.append((a, b, int(m.group(3) or 0), int(m.group(4) or 4), (m.group(5) or "").upper()))

    def at(self, frame):
        """(keys as "A+UP" or "-", the stylus as (x, y) or None)"""
        keys, touch = set(), None
        for a, b, period, hold, what in self.steps:
            if not a <= frame <= b or (period and (frame - a) % period >= hold):
                continue
            m = TOUCH_RE.match(what)
            if m:
                x, y, x2, y2 = (int(v) if v else None for v in m.groups())
                if x2 is not None and b > a:
                    x, y = (p + (q - p) * (frame - a) // (b - a) for p, q in ((x, x2), (y, y2)))
                touch = (x, y)
            else:
                keys.update(filter(None, what.split("+")))
        return "+".join(sorted(keys)) or "-", touch


def read_trace(path):
    """A KHR_TRACE_SYNC file: {frame: State}."""
    out = {}
    for line in Path(path).read_text().splitlines():
        w = line.split()
        if len(w) < 20:
            continue
        v = [None if x == "-" else int(x, 16) for x in w[1:]]
        vec = lambda i: None if v[i] is None else tuple(s32(x) for x in v[i:i + 3])  # noqa: E731
        out[int(w[0])] = State(v[0], v[1], v[2], v[3], v[4], v[5], vec(6), vec(9), vec(12), v[15], v[16], v[17], v[18])
    return out


def in_ram(p):
    return 0x02000000 <= p < 0x02400000


TRACK = ["!%x:8" % (SCENE_CTL + 8), "%x:14" % RANDOM, "!%x>2808:1" % SESSION, "!%x>208:4" % SESSION,
         "%x>304:4" % EVENT, "!%x>30c:4" % EVENT, "%x>7c:4" % PLAYERS, "%x>8>bc:c" % PLAYERS, "%x>14:18" % CAMERA,
         "%x>8>1d4>2:2" % PLAYERS] + ["!%x>%x:4" % (EVENT, 0x154 + 0x70 * i) for i in range(4)] + [
             "!%x:e" % GOD_AT, "!%x:4" % STRONG_AT]


def read_state(ds):
    """The same variables from the emulated DS, as its last run left them (ds.track(*TRACK) first). Overlay 1's are
    looked at only in the scene that loads it."""
    ctl, seed, session, room, depth, phase, count, pos, cam, hp = ds.tracked[:10]
    scene, pending = struct.unpack("<II", ctl)
    s = State(scene, pending, None, None, None, None, None, None, None, struct.unpack_from("<Q", seed, 12)[0], None,
              ds.frame - ds.lag, struct.unpack_from("<I", seed)[0])
    if scene != 2 or session is None:
        return s
    r = {"session": session[0], "room": struct.unpack("<I", room)[0]}
    if depth:
        depth = struct.unpack("<I", depth)[0]
        cur = struct.unpack("<I", ds.tracked[10 + depth])[0] if depth < 4 else 0
        r.update(phase=struct.unpack("<I", phase)[0], cursor=cur - ARENA_LO if cur else 0)
    if count and struct.unpack("<i", count)[0] > 0 and pos:
        r["pos"] = struct.unpack("<3i", pos)
        if cam:
            c = struct.unpack("<6i", cam)
            r.update(eye=c[:3], target=c[3:])
        if hp:
            r["hp"] = struct.unpack("<H", hp)[0]
    return s._replace(**r)


def place(s):
    """What must agree before the script goes on: the scene, the session's state, the room, whether the player is there
    (1) and the camera set (2: the field runs)."""
    return None if s is None else (s.scene, s.session, s.room, (s.pos is not None) + any(s.eye or ()))


class Follower:
    """The emulated DS playing a port script, `at` being the script's frame it is at.

    - Both in the same place: a turn of the main loop each (a frame each where the port has none: loads, movies).
    - The port's next frame is elsewhere and the DS is not there yet (it loads for longer): the clock waits, up to the
      frame before the port leaves; after `patience` frames the last second's keys are played again, over and over
      (an answer the DS's game was not ready for).
    - The DS gets somewhere: the clock goes to the frame the port got there, forward or back.
    - An event script moves on (its cursor changes) in step with the port's: the clock goes to that frame, if within
      `window`.
    same_luck: whenever the DS gets somewhere, its two random generators (seeded from the clock at boot) get the port's
    state, so a system sector's rooms and the fights go the same way for as long as the same draws are made.
    god, strong: KHR_CHEAT's switches, patched into the DS's code (not in turn battles).
    puppet: Sora is put where the port's Sora stands, every frame, when both are in the same room (fights and random
    walks part otherwise; not a play-through: only for looking at a place)."""

    def __init__(self, ds, script, trace, patience=600, window=400, puppet=False, god=False, strong=False, warps=(), same_luck=True, log=None):
        self.ds, self.script, self.trace = ds, script, trace
        ds.track(*TRACK)
        self.patience, self.window, self.puppet, self.god, self.strong, self.log = patience, window, puppet, god, strong, log
        self.at, self.waited, self.state = 0, 0, None
        self.last_frame = max(trace)
        self.arrivals = []  # (frame, place) in order
        self.cursors = {}  # event cursor -> the frames it is first at
        prev = None
        for f in sorted(trace):
            s = trace[f]
            if place(s) != place(prev):
                self.arrivals.append((f, place(s)))
            if s.cursor and (prev is None or s.cursor != prev.cursor):
                self.cursors.setdefault(s.cursor, []).append(f)
            prev = s
        self.warps = {f + -f % every for first, last, period, every in warps
                      for f in range(first, last + 1, period)}  # KHR_TELEPORT: the frames the port puts Sora elsewhere
        self.sights = {}  # (player, camera) -> the frames the port shows them, while they move
        for f in trace:
            if trace[f].pos and trace[f].eye and f - 1 in trace and trace[f - 1].pos != trace[f].pos:
                self.sights.setdefault((trace[f].pos, trace[f].eye), []).append(f)
        self.same_luck = same_luck
        self.batch, self.ahead = 0 if puppet else 8, []  # turns run ahead of need (0: none)
        self.stops = set(self.warps)  # script frames a batch must not run past
        self.stuck = None  # the event whose answer was played again
        self.seen_at = None
        self.lead = (0, 0)  # how far the DS is from the script by them, for how many turns
        self.jumps = []  # (DS frame, script frame before, after, why)

    def _jump(self, to, why):
        if to != self.at:
            self.jumps.append((self.ds.frame, self.at, to, why))
            if self.log:
                self.log("DS %d: script %d -> %d (%s)" % (self.ds.frame, self.at, to, why))
        self.at, self.waited = to, 0
        # what is still ahead was played with the keys of before: a few turns at most, and only after a jump by sight

    def _next(self):
        """The script's frame of the port's next main loop turn; the next frame when that is far off."""
        here = self.trace.get(self.at)
        if here is None:
            return self.at + 1
        for f in range(self.at + 1, self.at + 9):
            t = self.trace.get(f)
            if t is None or t.ticks > here.ticks:
                return f
        return self.at + 1

    def _run(self, keys, touch, look, target, hold):
        """One frame. Ahead of need: a batch of turns with the keys the script has next, while nothing happens; what
        came of them is handed out frame by frame (the DS itself is then up to a batch further on)."""
        if self.ahead:
            f = self.ahead.pop(0)
        elif look or touch or hold or not self.batch or target - self.at == 1:
            return self.ds.shot(1, keys, touch) if look else self.ds.run(1, keys, touch)
        else:
            turns, here = [keys], self.at
            while len(turns) < self.batch:
                self.at = target
                target = self._next()
                t = self.trace.get(target)
                if t is None or target - self.at == 1 or self.stops.intersection(range(self.at + 1, target + 1)) or place(t) != place(self.state) or (
                        self.script.at(target)[1]):
                    break
                turns.append(self.script.at(target - 1)[0])
            self.at = here
            self.ahead = self.ds.turns(4 * len(turns), turns)
            f = self.ahead.pop(0)
        self.ds.frame, self.ds.lag, self.ds.save_writes, self.ds.tracked = f
        return None

    def step(self, look=False):
        """One DS frame. look: returns its picture."""
        target, at = self._next(), self.at
        nxt = self.trace.get(target)
        hold = nxt is not None and self.state is not None and place(nxt) != place(self.state)
        if hold:
            self.waited += 1
            keys, touch = self.script.at(self.at)
            if self.waited > self.patience:
                keys, touch = self.script.at(self.at - 119 + self.waited % 120)
        else:
            self.waited = 0
            keys, touch = self.script.at(target - 1)  # what the port's turn at `target` reads: set at the VBlank before
        picture = self._run(keys, touch, look, target, hold)
        s, before = read_state(self.ds), self.state
        self.state = s
        # The DS drops frames where a turn of its main loop takes too long: the script goes on by the game's turns.
        # Where the port has none for a while (loads, movies) it goes on by frames.
        if not hold and (target - self.at == 1 or before is None or s.ticks > before.ticks):
            self.at = target
        if before is not None and place(s) != place(before) or self.waited == (240 if self.state and self.state.cursor and self.state.cursor ==
                                                                                getattr(self.trace.get(self.at), "cursor", 0) else self.patience):
            # The next place the port gets to (the DS also passes places the port is through within a frame); after
            # a long wait one further on, or the one the port is in.
            now = sum(1 for f, _ in self.arrivals if f <= self.at)
            far = 4 if self.waited >= self.patience else 1
            ahead = self.arrivals[now:now + far]
            # further on only past places the port leaves again at once
            near = [f for i, (f, p) in enumerate(ahead) if p == place(s) and f - ahead[0][0] <= 60]
            near += [f for f, p in self.arrivals[max(0, now - 1):now] if p == place(s) and 0 < self.at - f <= self.window
                     and place(s) != place(before)]
            back = [f for f in self.cursors.get(s.cursor, []) if s.cursor and f < self.at and
                    all(f >= g or g > self.at for g, _ in self.arrivals)]
            if near:
                self._jump(near[0], "arrived %s" % (place(s),))
                t, last = self.trace[self.at], self.trace.get(self.at - 1)
                # not where the port drew in that very frame: the DS may be yet to draw
                if self.same_luck and last and (last.seed, last.seed32) == (t.seed, t.seed32):
                    self.ds.poke(RANDOM, struct.pack("<I", t.seed32))
                    self.ds.poke(RANDOM + 12, struct.pack("<Q", t.seed))
            elif back and self.waited:
                # Stuck in an event: its question came up after the script had answered it. The answer again (the last
                # single presses, one after the other); if that was in vain, all it pressed since the event got there.
                answer = back[-1]
                if self.stuck != s.cursor:
                    for a in sorted((a for a, _, period, _, _ in self.script.steps if not period and
                                     back[-1] <= a <= self.at), reverse=True):
                        if answer != back[-1] and answer - a > 60:
                            break
                        answer = a - 4
                self.stuck = s.cursor if self.stuck != s.cursor else None
                self._jump(max(answer, back[-1]), "stuck at event %x" % s.cursor)
            elif self.log and self.waited == self.patience:
                self.log("DS %d: script %d, waiting: the DS is at %s" % (self.ds.frame, self.at, place(s)))
        elif before is not None and s.cursor and s.cursor != before.cursor:
            near = [f for f in self.cursors.get(s.cursor, []) if abs(f - self.at) <= self.window]
            if near:
                self._jump(min(near, key=lambda f: abs(f - self.at)), "event %x" % s.cursor)
        elif before is not None and s.ticks > before.ticks:
            self._align(before, at)
        self._warp(at)
        self._hands()
        return picture

    def _align(self, turn, at):
        """Sora and the camera move alike on both sides to the last bit, so they tell the turn: when the DS has been
        the same few turns off for three in a row (a load that took more turns), the script's clock is set by them.
        turn: the DS's state as its last turn ended, at: the script's frame then."""
        seen = [f - at for f in self.sights.get((turn.pos, turn.eye), []) if abs(f - at) <= 40]
        moved, self.seen_at = turn.pos != self.seen_at, turn.pos
        if len(seen) != 1 or not seen[0] or not moved:
            self.lead = (0, 0)
            return
        self.lead = (seen[0], self.lead[1] + 1 if self.lead[0] == seen[0] else 1)
        if self.lead[1] == 3:
            self._jump(self.at + self.lead[0], "seen moving")
            self.lead = (0, 0)

    def _warp(self, before):
        for f in range(before + 1, self.at + 1) if self.at - before < 60 else ():
            t = self.trace.get(f)
            if f in self.warps and t and t.pos and self.state.pos:
                self.ds.poke(self.ds.u32(self.ds.u32(PLAYERS) + 8) + 0xBC, struct.pack("<3i", *t.pos))

    def _hands(self):
        s, t = self.state, self.trace.get(self.at)
        if (self.god or self.strong) and not self.ahead:
            self._cheat()
        if self.puppet and s is not None and s.pos is not None and t is not None and place(t) == place(s):
            self.ds.poke(self.ds.u32(self.ds.u32(PLAYERS) + 8) + 0xBC, struct.pack("<3i", *t.pos))

    def _cheat(self):
        """KHR_CHEAT's switches in the DS's own code (overlay 21, loaded anew for every battle scene)."""
        god, strong = self.ds.tracked[14], self.ds.tracked[15]
        if self.god and god == GOD_WAS:
            self.ds.poke(GOD_AT, GOD_NOW)
        if self.strong and strong == STRONG_WAS and self.ds.peek(STRONG_HOOK, 24) in (bytes(24), STRONG_CODE):
            self.ds.poke(STRONG_HOOK, STRONG_CODE)
            off = STRONG_HOOK - ((STRONG_AT + 4) & ~3)
            self.ds.poke(STRONG_AT, struct.pack("<HH", 0xF000 | (off >> 12) & 0x7FF, 0xE800 | (off >> 1) & 0x7FE))


def warps_of(env):
    """KHR_TELEPORT's warps as (first, last, period, KHR_TRACE_PLAYER): they happen at the port's traced frames."""
    every = int(env.get("KHR_TRACE_PLAYER") or 1)
    out = []
    for w in filter(None, env.get("KHR_TELEPORT", "").split("+")):
        m = re.match(r"(\d+)(?:-(\d+)/(\d+))?:", w)
        out.append((int(m.group(1)), int(m.group(2) or m.group(1)), int(m.group(3) or 1), every))
    return out
