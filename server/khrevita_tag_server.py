#!/usr/bin/env python3
"""khReVita's Tag Mode server: friends who are not in the same house swap their avatar cards over it.

    python3 khrevita_tag_server.py            start it (the first start makes the settings file and a password)
    python3 khrevita_tag_server.py list       who has a card here
    python3 khrevita_tag_server.py delete ID  delete a player's card (it comes back if they do)
    python3 khrevita_tag_server.py block ID   delete it and never let that player in again
    python3 khrevita_tag_server.py blocks     who is kept out at the moment, and until when
    python3 khrevita_tag_server.py unblock ID (or an internet address, as blocks shows them)
    python3 khrevita_tag_server.py password   make up a good password, to put into the settings file

It keeps the latest card of each player and hands each player the others', so two players need not be there at the same
moment. One file, Python 3.8 or newer and nothing else; Linux, Windows, macOS, a Raspberry Pi. It listens on one UDP port
(27260), which the router has to forward to this computer. How to set it up, and what players and hosts can see of each other:
docs/tag_server.md. Stop it with Ctrl+C.

delete, block and unblock also work while the server runs: it does them within some seconds, or as it next starts."""
import argparse
import array
import configparser
import hashlib
import hmac
import ipaddress
import json
import math
import os
import re
import secrets
import select
import signal
import socket
import struct
import sys
import time

# --- what goes over the wire (docs/port/avatar_sector.md "Over the internet"; the game's side is port/runtime/khr_post.c) ----

PORT = 27260
MAGIC, VERSION = b"KhTS", 1
HELLO, CHALLENGE, LOGIN, WELCOME, POST, MAIL, FORGET, DONE, BYE = range(1, 10)
OK, FULL, BLOCKED, BAD_CARD = range(4)
ROUNDS = 20000
CARD = 128
SIZES = {HELLO: 64, LOGIN: 80, POST: 184, FORGET: 56, BYE: 56}  # what a player sends; every other size is not looked at
COOKIE_LASTS = 20  # seconds between a CHALLENGE and its LOGIN
SILENCE = 60  # a session without a word this long is over
HERE = 20  # a player heard this lately is here now
CARD_EVERY = 60  # seconds between two cards for one player
CHANGED_AFTER = 20 * 3600  # a player's card again for one who had it before: when it looks otherwise ...
SAME_AFTER = 72 * 3600  # ... and when it does not (the letter may have been lost; the game passes over one it still has)
ASK_AGAIN = 5  # the seconds a player is told to wait; the game goes by its own five
USED_MAX = 4096
BLOCKED_MAX = 1000

# --- who is kept out, and when (why these numbers: docs/port/avatar_sector.md "Who is kept out") ---
MINUTE, HOUR, DAY = 60, 3600, 86400
WINDOW = 10 * MINUTE  # what somebody does wrong is counted for this long
GUESSES = 20  # wrong passwords in a WINDOW from one address: it is blocked for an hour, then 4, 16, 24
HOLD = 120  # points in a WINDOW: a player with the password is held off for 10 minutes, then 40, 160, ... a day
LOGIN_POINTS, FLOOD_POINTS, BAD_CARD_POINTS = 1, 1, 6  # a login; a new question past the session's allowance; a card that is none
REMEMBERED = 7 * DAY  # after so long without another one the next block is a short one again
WATCHED_MAX = 4096  # addresses, and players, that are watched or kept out
CLOCK_JUMP = HOUR  # the computer's clock was set, when it is this far from the time that has passed
WRITE_EVERY = 10
MET_MAX = 300  # so many a player is known to have met; the earliest are forgotten
ALL_HELLOS = 5000  # a second


def digest(key, *parts):
    return hmac.new(key, b"".join(parts), hashlib.sha256).digest()


def head(kind, size):
    return MAGIC + struct.pack("<BBH", VERSION, kind, size)


def room_key(password, salt):
    return hashlib.pbkdf2_hmac("sha256", password.encode(), b"khTS room" + salt, ROUNDS)


class Keys:
    """One direction's of a session."""

    def __init__(self, session, side):
        self.mac = digest(session, side + b" mac")
        self.enc = digest(session, side + b" enc")

    def stream(self, data, counter):
        pad = b"".join(digest(self.enc, struct.pack("<II", counter, i)) for i in range((len(data) + 31) // 32))
        return bytes(a ^ b for a, b in zip(data, pad))

    def sign(self, data):
        return digest(self.mac, data)[:16]

    def seal(self, kind, session, counter, plain):
        packet = head(kind, 24 + len(plain) + 16) + session + struct.pack("<II", counter, 0) + self.stream(plain, counter)
        return packet + self.sign(packet)

    def good(self, packet):
        return hmac.compare_digest(self.sign(packet[:-16]), packet[-16:])


def session_keys(room, nonce, stamp, cookie, salt):
    session = digest(room, b"session", nonce, stamp, cookie, salt)
    return Keys(session, b"c"), Keys(session, b"s")


def text_ends(card, at, most):
    """The place behind a text of at most `most` characters that ends in its field and holds characters only; None: it does not."""
    for i in range(most + 1):
        c = card[at + i * 2] | card[at + i * 2 + 1] << 8
        if c == 0:
            return at + i * 2
        if c < 0x20 or 0x7F <= c < 0xA0 or 0xD800 <= c < 0xE000 or c >= 0xFFFE:
            return None
    return None


def clean_card(card):
    """The card as the game may have it, what it does not use cleared; None when it is not one (khr_air_card in
    port/runtime/khr_air.c has the same rules, and every game looks again)."""
    name, message = text_ends(card, 0x10, 10), text_ends(card, 0x26, 26)
    parts = struct.unpack_from("<I", card)[0]
    if name is None or message is None or parts >> 16 & 0x7F > 0x60 or parts >> 23 & 0x7F > 0x60:
        return None
    if any(card[at] >= limit for at, limit in ((0x64, 2), (0x65, 11), (0x66, 32), (0x67, 32), (0x68, 6), (0x6B, 16))):
        return None
    out = bytearray(card)
    for start, end in ((name, 0x26), (message, 0x64), (0x69, 0x6B), (0x6C, CARD)):
        out[start:end] = bytes(end - start)
    return bytes(out)


def look(card):
    """What the game knows an avatar by: its parts and its name. It refuses a letter that has both of one it holds."""
    return hashlib.sha256(card[:0x26]).hexdigest()[:16]


def words(card, at, most):
    """A card's text for the host's screen: nothing in it that a terminal would obey."""
    text = card[at:at + most * 2].decode("utf-16-le", "replace").split("\0")[0]
    return "".join(c if c.isprintable() else "?" for c in text)


# --- limits ------------------------------------------------------------------------------------------------------------------


class Allowance:
    """So many at once and so many a second for each address, in a table of a fixed size: addresses share places, by a rule
    nobody outside can know, and none is written down."""

    PLACES = 4096

    def __init__(self, burst, a_second, places=PLACES):
        self.burst, self.rate = float(burst), a_second
        self.left, self.when = array.array("d", [burst]) * places, array.array("d", [0]) * places
        self.key = secrets.token_bytes(16)

    def place(self, who, now):
        """The place, with what has come back to it since."""
        i = int.from_bytes(hashlib.blake2b(who, key=self.key, digest_size=4).digest(), "little") % len(self.left)
        self.left[i] = min(self.burst, self.left[i] + max(0.0, now - self.when[i]) * self.rate)
        self.when[i] = now
        return i

    def take(self, who, now):
        i = self.place(who.encode() if isinstance(who, str) else who, now)
        if self.left[i] < 1:
            return False
        self.left[i] -= 1
        return True


class Bucket:
    """The same for one."""

    def __init__(self, burst, a_second, now):
        self.burst, self.rate, self.left, self.when = float(burst), a_second, float(burst), now

    def any(self, now, keep=0):
        self.left, self.when = min(self.burst, self.left + max(0.0, now - self.when) * self.rate), now
        return self.left >= 1 + keep

    def take(self, now, keep=0):
        if not self.any(now, keep):
            return False
        self.left -= 1
        return True


class Watch:
    """Who did something wrong too often, and is kept out for a time, each time longer. The table has a fixed size: when it is full, those
    who are not kept out go first, then those who would be let in soonest. The clock is one that nobody can set."""

    def __init__(self, points, first, longest=DAY, most=WATCHED_MAX):
        self.points, self.first, self.longest, self.most = points, first, longest, most
        self.who = {}  # -> [points, since when, how many times kept out, until when]
        self.dirty = False

    def length(self, times):
        return min(self.longest, self.first * 4 ** min(times - 1, 10))

    def left(self, who, now):
        """The seconds somebody has still to wait."""
        e = self.who.get(who)
        return max(0.0, e[3] - now) if e else 0.0

    def strike(self, who, now, points=1):
        """The seconds, when this was once too often. What comes while somebody is kept out does not count: a game that asks on
        with a wrong password is not kept out for ever."""
        e = self.who.get(who)
        if not e:
            if len(self.who) >= self.most:
                self.tidy(now)
            e = self.who[who] = [0, now, 0, 0.0]
        if e[3] > now:
            return 0
        if now - e[1] >= WINDOW:
            e[0], e[1] = 0, now
        e[0] += points
        if e[0] < self.points:
            return 0
        times = e[2] + 1 if e[2] and now - e[3] < REMEMBERED else 1
        self.who[who] = [0, now, times, now + self.length(times)]
        self.dirty = True
        return self.length(times)

    def pardon(self, who):
        self.dirty |= who in self.who
        return self.who.pop(who, None) is not None

    def tidy(self, now):
        self.who = {k: e for k, e in self.who.items() if (now - e[3] < REMEMBERED if e[2] else now - e[1] < WINDOW)}
        if len(self.who) >= self.most:  # (a quarter at once, so that a flood does not sort the table for each of its packets)
            keep = sorted(self.who.items(), key=lambda i: (max(i[1][3] - now, 0), i[1][2], i[1][1]))[self.most // 4:]
            self.who = dict(keep)

    def kept(self, now, wall):
        """For the file: until when by the calendar, and how many times."""
        return {k: [int(wall + e[3] - now), e[2]] for k, e in self.who.items() if e[2]}

    def restore(self, kept, now, wall):
        """No longer than the block's own length, whatever the computer's clock says now or said then."""
        for k, (end, times) in list(kept.items())[:self.most]:
            self.who[k] = [0, now, times, now + min(end - wall, self.length(times))]


class Blocks:
    """The file with who is kept out for a time. It has internet addresses in it, which the one with the cards has not. The server
    can do without: a damaged one is put aside."""

    BIGGEST = 1 << 20

    def __init__(self, path, wall=time.time):
        self.path, self.wall, self.damaged = path, wall, None
        self.addresses, self.players = {}, {}
        if path and os.path.exists(path):
            try:
                self.read()
            except (OSError, ValueError, KeyError, TypeError, AttributeError, OverflowError, RecursionError) as e:
                self.addresses, self.players, self.damaged = {}, {}, type(e).__name__

    def read(self):
        with open(self.path, encoding="utf-8") as f:
            text = f.read(self.BIGGEST + 1)
        if len(text) > self.BIGGEST:
            raise ValueError("too long")
        d = json.loads(text)
        if d["version"] != 1:
            raise ValueError("version")
        for kind, out in (("addresses", self.addresses), ("players", self.players)):
            for who, (end, times) in d[kind].items():
                if not (is_address(who) if kind == "addresses" else is_id(who)) or type(end) is not int or type(times) is not int or not 1 <= times <= 1 << 31:
                    raise ValueError(kind)
                if abs(end) > 1 << 40:
                    raise ValueError("time")
                out[who] = (end, times)

    def write(self):
        write_whole(self.path, {"version": 1, "addresses": self.addresses, "players": self.players})


def is_address(text):
    try:
        return str(ipaddress.IPv4Address(text)) == text
    except ValueError:
        return False


def is_id(text):
    return re.fullmatch("[0-9a-f]{12}", text) is not None


def write_whole(path, d):
    """A new file, for its owner's eyes only, takes the old one's place once it is complete."""
    new = path + ".new"
    try:
        os.remove(new)  # (left by a computer that went off; never written through, whatever it is)
    except OSError:
        pass
    with os.fdopen(os.open(new, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w", encoding="utf-8") as f:
        f.write(json.dumps(d))  # (at once and on one line: many times faster than piece by piece)
        f.flush()
        os.fsync(f.fileno())
    os.replace(new, path)


# --- the players and their cards ----------------------------------------------------------------------------------------------


class Player:
    def __init__(self, key, seen, card=None, blocked=False, met=None):
        self.key, self.seen, self.blocked = key, seen, blocked
        self.met = met or {}  # who -> [the look their card had, when]
        self.next_card = 0.0  # (not kept)
        self.leave(card)

    def leave(self, card):
        self.card, self.look = card, look(card) if card else None


class BrokenFile(Exception):
    pass


class Book:
    """The one file with everything the server keeps. Written whole beside the old one, which it then replaces."""

    def __init__(self, path, wall=time.time):
        self.path, self.wall = path, wall
        self.salt, self.secret, self.room, self.players = secrets.token_bytes(16), secrets.token_bytes(32), "", {}
        self.dirty, self.written = False, 0.0
        if path and os.path.exists(path):
            self.read()

    def read(self):
        try:
            with open(self.path, encoding="utf-8") as f:
                d = json.load(f)
            if d["version"] != 1:
                raise ValueError("version")
            self.salt, self.secret, self.room = bytes.fromhex(d["salt"]), bytes.fromhex(d["secret"]), str(d["room"])
            if len(self.salt) != 16 or len(self.secret) != 32:
                raise ValueError("keys")
            for who, p in d["players"].items():
                if not is_id(who):
                    raise ValueError("player")
                card = clean_card(bytes.fromhex(p["card"]).ljust(CARD, b"\0")[:CARD]) if p["card"] else None
                met = {str(k): [str(v[0]), float(v[1])] for k, v in p["met"].items()}
                if not all(map(math.isfinite, [float(p["seen"])] + [m[1] for m in met.values()])):
                    raise ValueError("time")
                self.players[who] = Player(str(p["key"]), float(p["seen"]), card, bool(p["blocked"]), met)
        except (OSError, ValueError, KeyError, TypeError, AttributeError, IndexError) as e:
            raise BrokenFile("%s cannot be read (%s: %s). Put a copy of it back, or move it away to start with no cards."
                             % (self.path, type(e).__name__, e))

    def write(self):
        players = {who: {"key": p.key, "seen": int(p.seen), "card": p.card.hex() if p.card else "", "blocked": p.blocked,
                         "met": {k: [v[0], int(v[1])] for k, v in p.met.items()}} for who, p in self.players.items()}
        d = {"version": 1, "salt": self.salt.hex(), "secret": self.secret.hex(), "room": self.room, "players": players}
        write_whole(self.path, d)
        self.dirty = False

    def name_of(self, key):
        """The id others see: the server's own number for the player, nothing of theirs. It stands where a DS has its MAC address."""
        raw = bytearray(digest(self.secret, b"player", key.encode())[:6])
        raw[0] = raw[0] & 0xFC | 2
        return raw.hex()

    def tag(self, who):
        return digest(self.secret, b"tag", who.encode(), self.players[who].look.encode())[:8]

    def remove(self, who):
        self.players.pop(who, None)
        for p in self.players.values():
            p.met.pop(who, None)
        self.dirty = True

    def clock_moved(self, by):
        """The computer's clock was set (a Raspberry Pi has none of its own and wakes up years ago), or the computer slept: that is no
        time in which players stayed away, and nothing may lie in the future."""
        now = self.wall()
        for p in self.players.values():
            p.seen = min(p.seen + max(0, by), now)
            for m in p.met.values():
                m[1] = min(m[1], now)
        self.dirty = True

    def expire(self, days):
        old = self.wall() - days * 86400
        gone = [who for who, p in self.players.items() if p.seen < old and not p.blocked]
        for who in gone:
            self.remove(who)
        return gone


# --- the server ---------------------------------------------------------------------------------------------------------------


class Session:
    def __init__(self, name, address, who, up, down, now):
        self.name, self.address, self.who, self.up, self.down = name, address, who, up, down
        self.heard, self.counter, self.question, self.answer, self.tag = now, 0, None, None, bytes(8)
        self.questions, self.repeats = Bucket(10, 2, now), Bucket(10, 2, now)


class Server:
    """answer() is all there is to a packet: bytes and where they came from in, the answer or None out. No socket in here."""

    def __init__(self, book, password, players=100, days=60, new_an_hour=10, log=print, clock=time.monotonic, shared=False, blocks=None):
        self.shared = shared  # everybody comes from one address (a container's), so an address says nothing about who it is
        self.book, self.limit, self.days, self.write_line, self.clock = book, players, days, log, clock
        self.room = room_key(password, book.salt)
        self.boot = secrets.token_bytes(32)
        now = self.clock()
        self.sessions = {}  # name (8 bytes) -> Session: at most one a player
        self.used = {}  # a CHALLENGE's cookie that logged in -> (until, address, the answer): once each
        # HELLO, by address and port, by address, and all: anybody can send it in anybody's name, so nobody is blocked for it
        self.hellos, self.address_hellos = Allowance(30, 3, 65536), Allowance(200, 200, 65536)
        self.all_hellos = Bucket(ALL_HELLOS, ALL_HELLOS, now)
        self.homes = {}  # addresses players were let in from: the limit for all is not theirs
        self.tries = Allowance(6, 0.5, 65536)  # LOGINs with one cookie
        self.guessers, self.held = Watch(GUESSES, HOUR), Watch(HOLD, 10 * MINUTE)
        self.all_wrong = Bucket(100, 1 / 10, now) if shared else Bucket(300, 1 / 2, now)
        self.guessing = False  # so many that players who are new have to wait
        self.wrong_before = {}  # the last wrong LOGINs: a game says each six times
        self.new = Allowance(max(1, new_an_hour), new_an_hour / 3600)
        self.lines, self.left_out = Bucket(200, 1, now), 0
        self.counts = dict.fromkeys(("turned away", "wrong passwords", "from blocked addresses", "from players held off", "over a limit", "errors"), 0)
        self.swept, self.looked, self.calendar = now, now, book.wall()
        self.blocks = blocks or Blocks("")
        self.guessers.restore(self.blocks.addresses, now, book.wall())
        self.held.restore(self.blocks.players, now, book.wall())

    def log(self, text, weighty=False):
        """200 at once and 60 a minute, whatever happens; the others are counted. What tells of a block has the last of it."""
        if self.lines.take(self.clock(), 0 if weighty else 50):
            self.write_line(text)
        else:
            self.left_out += 1

    def answer(self, data, address):
        if len(data) < 8 or data[:4] != MAGIC or data[4] != VERSION or SIZES.get(data[5]) != len(data) or data[6] | data[7] << 8 != len(data):
            self.counts["turned away"] += 1
            return None
        now = self.clock()
        if data[5] == HELLO:
            return self.hello(data, address, now)
        if data[5] == LOGIN:
            return self.login(data, address, now)
        return self.sealed(data, address, now)

    def cookie(self, address, nonce, stamp):
        return digest(self.boot, b"cookie", ("%s %d" % address).encode(), nonce, stamp)[:16]

    def hello(self, data, address, now):
        """Anybody may ask, also with somebody else's address: as many bytes go back as came, and nothing is remembered."""
        if not (self.hellos.take("%s %d" % address, now) and (self.shared or self.address_hellos.take(address[0], now))
                and (address[0] in self.homes or self.all_hellos.take(now))):
            self.counts["over a limit"] += 1
            return None
        nonce, stamp = data[8:24], struct.pack("<I", int(now) & 0xFFFFFFFF)
        return head(CHALLENGE, 64) + nonce + stamp + bytes(4) + self.cookie(address, nonce, stamp) + self.book.salt

    def login(self, data, address, now):
        nonce, stamp, cookie = data[8:24], data[24:28], data[32:48]
        # the cookie shows that what we send to this address arrives there
        if (int(now) - struct.unpack("<I", stamp)[0]) & 0xFFFFFFFF > COOKIE_LASTS or not hmac.compare_digest(cookie, self.cookie(address, nonce, stamp)):
            self.counts["turned away"] += 1
            return None
        if cookie in self.used:  # the same packet again: the answer was lost, or somebody else sends it
            session = self.sessions.get(cookie[:8])
            _, where, question, reply = self.used[cookie]
            return reply if where == address and question == data and (session is None or session.counter == 0) else None
        if len(self.used) >= USED_MAX or not self.tries.take(cookie, now):
            self.counts["over a limit"] += 1
            return None
        blocked = not self.shared and self.guessers.left(address[0], now) > 0
        up, down = session_keys(self.room, nonce, stamp, cookie, self.book.salt)
        if not up.good(data):
            self.wrong(data, address, now, blocked)
            return None
        key = hashlib.sha256(up.stream(data[48:64], 0)).hexdigest()
        # A right password from a blocked address, or while very many are tried, is met with the same silence, or guessing would go on; but
        # not from who has been here before: nobody can lock those out, not even from the same address.
        if (blocked or not self.all_wrong.any(now)) and self.book.name_of(key) not in self.book.players:
            self.counts["from blocked addresses" if blocked else "over a limit"] += 1
            return None
        status, who = self.admit(key, address, now)
        reply = down.seal(WELCOME, cookie[:8], 0, bytes([status]) + bytes(15))
        if status == OK:  # (a refusal is not kept: the same question gets it again)
            self.used[cookie] = (now + COOKIE_LASTS + 2, address, data, reply)
            for s in [s for s in self.sessions.values() if s.who == who]:
                del self.sessions[s.name]
            self.sessions[cookie[:8]] = Session(cookie[:8], address, who, up, down, now)
            if not self.shared:
                self.homes.pop(address[0], None)
                self.homes[address[0]] = True
                if len(self.homes) > 1024:
                    del self.homes[next(iter(self.homes))]
            self.log("player %s is here (%s:%d)" % (who, *address))
        return reply

    def wrong(self, data, address, now, blocked):
        """A wrong password from an address that is the sender's own, as the cookie has shown."""
        if blocked:  # (not counted among all: one address alone must not make new players wait)
            self.counts["from blocked addresses"] += 1
            return
        guess = data[-16:]
        if guess in self.wrong_before:
            return
        self.wrong_before[guess] = True
        if len(self.wrong_before) > 1024:
            del self.wrong_before[next(iter(self.wrong_before))]
        self.counts["wrong passwords"] += 1
        if not self.all_wrong.take(now) and not self.guessing:
            self.guessing = True
            self.log("very many wrong passwords: until that stops, only players who were here before get in", True)
        if not self.shared:
            seconds = self.guessers.strike(address[0], now)
            if seconds:
                self.log("%s is blocked for %s: %d wrong passwords" % (address[0], how_long(seconds), GUESSES), True)

    def misbehaved(self, who, points, what, now):
        """A player with the password, proven by a packet nobody else can have made. Whether that was once too often."""
        seconds = self.held.strike(who, now, points)
        if seconds:
            for s in [s for s in self.sessions.values() if s.who == who]:
                del self.sessions[s.name]
            self.log("player %s is held off for %s: %s" % (who, how_long(seconds), what), True)
        return seconds > 0

    def admit(self, key, address, now):
        who = self.book.name_of(key)
        p = self.book.players.get(who)
        if p and p.blocked:
            self.log("player %s is blocked and was turned away (%s:%d)" % (who, *address))
            return BLOCKED, who
        if self.held.left(who, now):
            self.counts["from players held off"] += 1
            return FULL, who  # (the game asks again after a minute, then after five)
        if not p:
            if self.count() >= self.limit:
                self.sweep_old()
            if self.count() >= self.limit:
                self.log("the server is full: a new player was turned away (%s:%d)" % address)
                return FULL, who
            if not self.shared and not self.new.take(address[0], now):
                self.log("too many new players from one address in an hour (%s:%d)" % address)
                return FULL, who
        if self.misbehaved(who, LOGIN_POINTS, "came in over and over", now):  # (a refusal does not count: it is asked for again when it was lost)
            return FULL, who
        if not p:
            p = self.book.players[who] = Player(key, 0)
            self.log("player %s is new" % who)
        p.seen = self.book.wall()
        self.book.dirty = True
        return OK, who

    def count(self):
        return sum(not p.blocked for p in self.book.players.values())

    def sealed(self, data, address, now):
        s = self.sessions.get(data[8:16])
        if not s or s.address != address:
            self.counts["turned away"] += 1
            return None
        counter = struct.unpack_from("<I", data, 16)[0]
        if counter == s.counter and data == s.question:  # it was lost on the way
            return s.answer if s.repeats.take(now) else None
        # (looked at before anything is counted: somebody on the way who sends rubbish or old packets in a player's name takes nothing from them)
        if counter <= s.counter or not s.up.good(data):
            self.counts["turned away"] += 1
            return None
        if not s.questions.take(now):  # a game asks once in five seconds; this is ten times that
            self.counts["over a limit"] += 1
            self.misbehaved(s.who, FLOOD_POINTS, "a flood of questions", now)
            return None
        s.heard, s.counter, s.question, s.answer = now, counter, data, None
        plain = s.up.stream(data[24:-16], counter)
        if data[5] == BYE:
            self.had(s, plain[:8], now)
            self.end(s, "left")
        elif data[5] == FORGET:
            s.answer = s.down.seal(DONE, s.name, counter, bytes(16))
            self.book.remove(s.who)
            # (the session stays a moment without its player, in case the answer is lost)
            self.log("player %s had their card deleted" % s.who)
        else:
            s.answer = s.down.seal(MAIL, s.name, counter, self.post(s, plain, now))
        return s.answer

    def post(self, s, plain, now):
        me = self.book.players.get(s.who)
        if not me:  # deleted by the host, or by the player, while here
            return bytes([FULL]) + bytes(143)
        status, card = OK, clean_card(plain[16:16 + 0x5E] + bytes(6) + plain[16 + 0x64:])
        self.had(s, plain[:8], now)
        me.seen = self.book.wall()
        if card is None:
            status = BAD_CARD
            if self.misbehaved(s.who, BAD_CARD_POINTS, "cards that are none", now):
                return bytes([FULL]) + bytes(143)
        elif card != me.card:
            me.leave(card)
            self.book.dirty = True
        here = {o.who for o in self.sessions.values() if o.who != s.who and now - o.heard < HERE}
        reply = bytes([status, 0, min(len(here), 255), ASK_AGAIN]) + bytes(4)
        whose = self.choose(s.who, here) if plain[8] == 1 and me.card and now >= me.next_card else None
        if whose is None:
            return reply + bytes(8 + CARD)
        card = bytearray(self.book.players[whose].card)
        card[0x5E:0x64] = bytes.fromhex(whose)
        return bytes([status, 1]) + reply[2:] + self.book.tag(whose) + bytes(card)

    def choose(self, who, here):
        """Whose card comes next: none that looks like one they had in the last days, or like their own; nobody twice a day.
        Those who are here first, then those never met, then the latest visitor."""
        me, now = self.book.players[who], self.book.wall()
        looks = {m[0] for m in me.met.values() if now - m[1] < SAME_AFTER} | {me.look}
        best = None
        for other, p in self.book.players.items():
            if other == who or p.blocked or not p.card or p.look in looks:
                continue
            met = me.met.get(other)
            if met and now - met[1] < CHANGED_AFTER:
                continue
            rank = (other in here, met is None, p.seen)
            if best is None or rank > best[0]:
                best = (rank, other)
        return best and best[1]

    def had(self, s, tag, now):
        """The game says which card it had last. Until then the same one is offered again."""
        who, me = s.who, self.book.players.get(s.who)
        if not me or tag == s.tag:
            return
        s.tag = tag
        for other, p in self.book.players.items():
            if p.card and other != who and self.book.tag(other) == tag:
                before, wall = me.met.get(other), self.book.wall()
                if before and before[0] == p.look and wall - before[1] < SAME_AFTER:
                    return  # (said again after a new login)
                me.met[other] = [p.look, wall]
                if len(me.met) > MET_MAX:
                    del me.met[min(me.met, key=lambda k: me.met[k][1])]
                me.next_card = now + CARD_EVERY
                self.book.dirty = True
                self.log("player %s met %s" % (who, other))
                return

    def end(self, s, why):
        self.sessions.pop(s.name, None)
        if s.who in self.book.players:
            self.book.dirty = True
            self.log("player %s %s" % (s.who, why))

    def sweep_old(self):
        for who in self.book.expire(self.days):
            self.log("player %s was not here for %d days: card deleted" % (who, self.days))

    def sweep(self):
        """Now and then: what is over goes, and what was turned away is counted, not listed."""
        now, calendar = self.clock(), self.book.wall()
        moved = calendar - self.calendar - (now - self.looked)
        self.looked, self.calendar = now, calendar
        if abs(moved) > CLOCK_JUMP:
            self.book.clock_moved(moved)
            self.guessers.dirty = True  # (their ends by the calendar are others now)
        if self.guessing and self.all_wrong.any(now, self.all_wrong.burst / 2):
            self.guessing = False
            self.log("the wrong passwords have stopped: new players get in again", True)
        self.used = {c: u for c, u in self.used.items() if u[0] > now}
        for s in list(self.sessions.values()):
            if now - s.heard > SILENCE:
                self.end(s, "has gone quiet")
        if now - self.swept >= 60:
            self.swept = now
            self.sweep_old()
            self.guessers.tidy(now)
            self.held.tidy(now)
            if self.left_out:
                self.counts["lines left out here"] = self.left_out
            if any(self.counts.values()):
                self.write_line("in the last minute: " + ", ".join("%d %s" % (n, what) for what, n in self.counts.items() if n))
                self.counts.pop("lines left out here", None)
                self.counts, self.left_out = dict.fromkeys(self.counts, 0), 0

    def write_blocks(self):
        if self.guessers.dirty or self.held.dirty:
            now, wall = self.clock(), self.book.wall()
            self.blocks.addresses, self.blocks.players = self.guessers.kept(now, wall), self.held.kept(now, wall)
            self.blocks.write()
            self.guessers.dirty = self.held.dirty = False

    def do(self, command, who):
        """The host's delete, block and unblock."""
        if command == "unblock" and is_address(who):
            self.log("unblock %s: %s" % (who, "done" if self.guessers.pardon(who) else "it is not blocked"), True)
            return
        pardoned = command == "unblock" and self.held.pardon(who)
        p = self.book.players.get(who)
        if pardoned and not (p and p.blocked):
            self.log("unblock %s: done" % who, True)
            return
        if not p:
            self.log("%s: there is no player %s" % (command, who))
            return
        for s in [s for s in self.sessions.values() if s.who == who]:
            del self.sessions[s.name]
        if command == "block" and sum(o.blocked for o in self.book.players.values()) < BLOCKED_MAX:
            key = p.key
            self.book.remove(who)
            self.book.players[who] = Player(key, self.book.wall(), blocked=True)
        elif command == "delete" and not p.blocked or command == "unblock" and p.blocked:
            self.book.remove(who)
        else:
            self.log("%s %s: nothing to do" % (command, who))
            return
        self.log("%s %s: done" % (command, who))


def how_long(seconds):
    n, unit = (seconds // HOUR, "hour") if seconds >= 3 * HOUR or seconds == HOUR else (max(1, seconds // MINUTE), "minute")
    return "%d %s%s" % (n, unit, "" if n == 1 else "s")


# --- running it -----------------------------------------------------------------------------------------------------------------

SETTINGS = """# khReVita Tag Mode server (docs/tag_server.md). Start the server again after a change.
[server]
# What players type under Room password: 8 to 63 letters, digits and signs. Give it to friends only. With a new
# password everybody starts anew: the old cards are put aside.
password = %s
# The UDP port, which the router forwards to this computer.
port = %d
# How many players can have a card here, and after how many days without a visit a card goes.
players = 100
days = 60
# How many new players one internet address may bring in an hour.
new_an_hour = 10
"""


def make_password():
    letters = "abcdefghjkmnpqrstuvwxyz23456789"  # none that look alike
    return "-".join("".join(secrets.choice(letters) for _ in range(4)) for _ in range(3))


def stamp_log(text):
    print(time.strftime("%Y-%m-%d %H:%M:%S ") + text, flush=True)


COMMON = """password passwort passw pass word secret letmein welcome admin administrator login master guest user test hello iloveyou love
princess dragon monkey shadow sunshine football baseball soccer superman batman pokemon nintendo playstation sony vita psvita game gamer
games player server changeme default abc qwerty qwertz azerty asdf trustno whatever freedom computer internet summer winter spring autumn
michael jordan charlie ashley daniel jessica thomas killer starwars minecraft kingdom hearts heart recoded coded khrevita tag mode tagmode
sora riku kairi roxas axel xion ventus terra aqua donald goofy mickey keyblade heartless nobody organization disney friends friend family
room house home my the our""".split()


def weakness(password):
    """What makes a password easy to guess; None: nothing seen. A rough look, not a promise."""
    low = password.lower()
    letters = "".join(c for c in low.translate(str.maketrans("0134578@$!", "oieasttasi")) if c.isalpha())
    rows = ("abcdefghijklmnopqrstuvwxyz", "01234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm")
    pairs = [low[i:i + 2] for i in range(len(low) - 1)]
    walked = sum(any(p in row or p[::-1] in row for row in rows) for p in pairs)
    known, rest = 0, letters
    for word in sorted(COMMON, key=len, reverse=True):
        if word in rest:
            known, rest = known + 1, rest.replace(word, "")
    if len(password) < 10:
        return "it is short"
    if low.isdigit():
        return "it has digits only"
    if len(set(low)) < 6:
        return "it has the same few characters again and again"
    if walked * 10 >= len(pairs) * 7:
        return "it runs along the keyboard or the alphabet"
    if known and known <= 3 and len(rest) <= 3:
        return "it is made of common words"
    return None


def exposed(path):
    """Makes a file the owner's alone where others on this computer could read it. The line to say about it, or None."""
    try:
        mode = os.stat(path).st_mode
        if os.name == "nt" or not mode & 0o077:
            return None
        os.chmod(path, mode & 0o700)
        return "%s could be read by others on this computer; now only you can" % path
    except FileNotFoundError:
        return None
    except OSError:
        return "%s can be read by others on this computer, and that could not be changed" % path


def warnings(password, folder, windows=os.name == "nt", home=None, root=None):
    """What the host should know as the server starts."""
    why = weakness(password)
    if why:
        yield ("THE ROOM PASSWORD IS EASY TO GUESS: %s. The server works with it, but strangers could get in. \"python3 khrevita_tag_server.py password\" "
               "makes up a good one: put that into the settings file and tell your friends." % why)
    if root is None:
        try:
            if windows:
                import ctypes
                root = bool(ctypes.windll.shell32.IsUserAnAdmin())
            else:
                root = os.geteuid() == 0
        except (ImportError, AttributeError, OSError):
            root = False
    if root:
        yield ("started as %s, which it does not need: if somebody found a hole in it, they would have the whole computer. Start it as an ordinary user."
               % ("administrator" if windows else "root"))
    if windows:
        home = home or os.environ.get("USERPROFILE", "")
        inside = home and os.path.normcase(os.path.abspath(folder)).startswith(os.path.normcase(os.path.abspath(home)) + os.sep)
        if not inside:
            yield "other people who use this computer may be able to read the password in %s. A folder inside your own user folder is safer." % folder
    elif os.path.isdir(folder) and os.stat(folder).st_mode & 0o002:
        yield "everybody on this computer may change the files in %s. Put the server into a folder of your own." % folder


class Trouble(Exception):
    pass


def settings(path, args):
    if not os.path.exists(path):
        with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w", encoding="utf-8") as f:
            f.write(SETTINGS % (make_password(), PORT))
        print("Made %s, with a new password in it." % path)
    c = configparser.RawConfigParser()
    try:
        c.read(path, encoding="utf-8-sig")
        s = c["server"]
        password, port = s.get("password", "").strip(), args.port or s.getint("port", PORT)
        players, days, new = s.getint("players", 100), s.getint("days", 60), s.getint("new_an_hour", 10)
    except (configparser.Error, KeyError, ValueError, UnicodeDecodeError) as e:
        raise Trouble("%s: %s" % (path, type(e).__name__ if isinstance(e, KeyError) else e))
    for name, v, low, high in (("port", port, 1, 65535), ("players", players, 2, 1000), ("days", days, 1, 3650), ("new_an_hour", new, 1, 10000)):
        if not low <= v <= high:
            raise Trouble("%s: %s has to be from %d to %d" % (path, name, low, high))
    if not 8 <= len(password) or len(password.encode()) > 63:
        raise Trouble("%s: the password has to have 8 to 63 characters" % path)
    return password, port, players, days, new


def open_book(path, password):
    book = Book(path)
    room = hashlib.sha256(b"khTS which room" + room_key(password, book.salt)).hexdigest()
    if book.room and book.room != room:
        os.replace(path, path + ".old")
        print("The password is a new one: the cards of the old one are in %s.old." % path)
        book = Book(path)
        room = hashlib.sha256(b"khTS which room" + room_key(password, book.salt)).hexdigest()
    book.room = room
    book.write()
    return book


def take_orders(server, path):
    """Whether there were any."""
    try:
        os.replace(path, path + ".now")
    except OSError:
        return False  # there are none
    try:
        with open(path + ".now", encoding="utf-8", errors="replace") as f:
            lines = f.read(1 << 16).splitlines()
        os.remove(path + ".now")
    except OSError as e:
        server.log("the orders in %s.now cannot be read (%s)" % (path, e.strerror))
        return False
    for line in lines:
        command, _, who = line.strip().partition(" ")
        if command in ("delete", "block", "unblock") and is_id(who) or command == "unblock" and is_address(who):
            server.do(command, who)
    return True


def open_blocks(path, log):
    blocks = Blocks(path)
    if blocks.damaged:
        try:
            os.replace(path, path + ".damaged")
        except OSError:
            pass
        log("the list of blocks was damaged (%s) and is now %s.damaged; it starts empty" % (blocks.damaged, path))
    return blocks


class Keeper:
    """When the files are written: ten seconds apart at least, and never for more than a fiftieth of the time."""

    def __init__(self, server, log):
        self.server, self.log, self.next = server, log, 0.0

    def look(self, now, at_once=False):
        s = self.server
        if not (s.book.dirty or s.guessers.dirty or s.held.dirty) or now < self.next and not at_once:
            return
        begun = time.monotonic()
        try:
            if s.book.dirty:
                s.book.write()
            s.write_blocks()
        except OSError as e:
            self.log("the files cannot be written (%s); trying again" % e)
        self.next = now + max(WRITE_EVERY, 50 * (time.monotonic() - begun))


def run(args, files):
    password, port, players, days, new = settings(files["settings"], args)
    for line in warnings(password, args.dir):
        stamp_log("WARNING: " + line)
    for path in (files["settings"], files["book"], files["blocks"], files["book"] + ".old"):
        line = exposed(path)
        if line:
            stamp_log(line)
    book = open_book(files["book"], password)
    server = Server(book, password, players, days, new, log=stamp_log, clock=lambda: time.monotonic() * args.test_speed, shared=args.shared,
                    blocks=open_blocks(files["blocks"], stamp_log))
    keeper = Keeper(server, stamp_log)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.bind((args.bind, port))
    except OSError as e:
        raise Trouble("UDP port %d cannot be had (%s). Does the server run already?" % (port, e))
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)  # (more room for a friend's packet beside a flood)
    except OSError:
        pass
    sock.setblocking(False)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    stamp_log("listening on UDP port %d; %d of %d players; the room password is in %s" % (port, server.count(), players, files["settings"]))
    last = 0.0
    try:
        while True:
            select.select([sock], [], [], 1.0)
            for _ in range(200):
                try:
                    data, address = sock.recvfrom(2048)
                except BlockingIOError:
                    break
                except OSError:  # (Windows: an earlier answer found nobody, or a packet was too long)
                    continue
                try:
                    reply = server.answer(data, address)
                except Exception as e:  # noqa: BLE001 (a mistake in here that one packet finds must not end the server for all)
                    server.counts["errors"] += 1
                    server.log("a packet could not be dealt with (%s in line %d)" % (type(e).__name__, last_line(e)))
                    continue
                if reply:
                    try:
                        sock.sendto(reply, address)
                    except OSError:
                        pass  # as if lost on the way
            now = time.monotonic()
            if now - last >= 1:
                last = now
                server.sweep()
                keeper.look(now, at_once=take_orders(server, files["orders"]))  # (the host looks at the list next)
    except KeyboardInterrupt:
        pass
    finally:
        sock.close()
        server.guessers.dirty = book.dirty = True
        keeper.look(0, at_once=True)
        stamp_log("stopped")


def last_line(e):
    at = e.__traceback__
    while at.tb_next:
        at = at.tb_next
    return at.tb_lineno


def show(files):
    if not os.path.exists(files["book"]):
        print("No cards yet: %s is not there." % files["book"])
        return
    book = Book(files["book"])
    print("%-12s  %-16s  %-10s  %s" % ("ID", "last here", "name", "message"))
    for who, p in sorted(book.players.items(), key=lambda i: -i[1].seen):
        name, message = ("(blocked)", "") if p.blocked else ("(no card yet)", "") if not p.card else (words(p.card, 0x10, 10), words(p.card, 0x26, 26))
        print("%-12s  %-16s  %-10s  %s" % (who, clock_text(p.seen), name, message))


def clock_text(t):
    try:
        return time.strftime("%Y-%m-%d %H:%M", time.localtime(t))
    except (OverflowError, ValueError, OSError):
        return "?"


def show_blocks(files):
    now, blocks = time.time(), Blocks(files["blocks"])
    book = Book(files["book"]) if os.path.exists(files["book"]) else None
    rows = [(who, clock_text(end), "wrong passwords") for who, (end, _) in blocks.addresses.items() if end > now]
    rows += [(who, clock_text(end), "a player who asked far too much") for who, (end, _) in blocks.players.items() if end > now]
    rows += [(who, "you unblock them", "a player you blocked") for who, p in (book.players.items() if book else ()) if p.blocked]
    if blocks.damaged:
        print("%s is damaged (%s)." % (files["blocks"], blocks.damaged))
    if not rows:
        print("Nobody is blocked.")
        return
    print("%-15s  %-16s  %s" % ("who", "until", "why"))
    for row in rows:
        print("%-15s  %-16s  %s" % row)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", nargs="?", default="run", choices=["run", "list", "delete", "block", "unblock", "blocks", "password"])
    ap.add_argument("id", nargs="?", help="a player's ID, as list shows it; for unblock also an internet address")
    ap.add_argument("--dir", default=os.path.dirname(os.path.abspath(__file__)), help="where the settings and the cards are (default: beside this file)")
    ap.add_argument("--port", type=int, help="the UDP port, instead of the settings file's")
    ap.add_argument("--bind", default="0.0.0.0", help="the address of this computer to listen on (default: all of them)")
    ap.add_argument("--shared", action="store_true", help="all players come from one address, as in a container: do not count by address what would hurt them all")
    ap.add_argument("--test-speed", type=float, default=1.0, help=argparse.SUPPRESS)  # tools/tagservertest.py's: its minutes are shorter
    args = ap.parse_args(argv)
    files = {k: os.path.join(args.dir, "khrevita_tag_server." + v) for k, v in (("settings", "ini"), ("book", "json"), ("orders", "todo"), ("blocks", "blocks.json"))}
    for out in (sys.stdout, sys.stderr):
        if hasattr(out, "reconfigure"):
            out.reconfigure(errors="replace")  # (a name in letters this terminal does not have)
    try:
        if args.command == "run":
            run(args, files)
        elif args.command == "list":
            show(files)
        elif args.command == "blocks":
            show_blocks(files)
        elif args.command == "password":
            print(make_password())
        else:
            if not is_id(args.id or "") and not (args.command == "unblock" and is_address(args.id or "")):
                raise Trouble("%s needs a player's ID: 12 digits and letters, as list shows them" % args.command)
            with open(files["orders"], "a", encoding="utf-8") as f:
                f.write("%s %s\n" % (args.command, args.id))
            print("The server does it within some seconds, or as it next starts.")
    except (Trouble, BrokenFile, OSError) as e:
        print("khrevita_tag_server: %s" % e, file=sys.stderr)
        if os.name == "nt" and sys.stdin and sys.stdin.isatty():
            input("Press Enter to close.")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
