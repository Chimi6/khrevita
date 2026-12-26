#!/usr/bin/env python3
"""khReVita's Tag Mode server: friends who are not in the same house swap their avatar cards over it.

    python3 khrevita_tag_server.py            start it (Windows: a double click on the file, or py khrevita_tag_server.py)

The first start makes up a password. The window then says what to give to friends and what to set in the router, once. Type help into it to see
what else it does. It keeps the latest card of each player and hands each player the others', so two players need not be there at the same moment. One
file, Python 3.8 or newer and nothing else; Linux, Windows, macOS, a Raspberry Pi. Stop it with stop or Ctrl+C. The whole guide: docs/tag_server.md.

From another terminal, or where there is no window (it does them within some seconds, or as it next starts):

    ... list              who has a card here
    ... delete NAME       delete a player's card (it comes back if they do); a name or an ID, as list shows them
    ... block NAME        delete it and never let that player in again
    ... unblock NAME      or an internet address, as blocks shows them
    ... blocks            who is kept out at the moment, and until when
    ... password          make up a good password, to put into the settings file"""
from __future__ import print_function

import os
import sys

if sys.version_info < (3, 8):  # (before anything an old Python does not know; and nothing in this file may be written so that one cannot read it)
    print("This computer's Python is too old for the server: it is %d.%d. Get the current one from https://www.python.org/downloads/ and start the server again." % sys.version_info[:2])
    if os.name == "nt":
        print("Press Enter to close this window.")
        sys.stdin.readline()
    sys.exit(1)

import argparse
import array
import configparser
import errno
import hashlib
import hmac
import ipaddress
import itertools
import json
import math
import queue
import re
import secrets
import select
import signal
import socket
import struct
import threading
import time
import unicodedata

# --- what goes over the wire (docs/port/avatar_sector.md "Over the internet"; the game's side is port/runtime/khr_post.c) ----

PORT = 27260
MAGIC, VERSION = b"KhTS", 2
HELLO, CHALLENGE, LOGIN, WELCOME, POST, MAIL, FORGET, DONE, BYE = range(1, 10)
OK, FULL, BLOCKED, BAD_CARD = range(4)
ROUNDS = 20000
CARD = 128
SIZES = {HELLO: 96, LOGIN: 144, POST: 184, FORGET: 56, BYE: 56}  # what a player sends; every other size is not looked at
COOKIE_LASTS = 20  # seconds between a CHALLENGE and its LOGIN
SILENCE = 60  # a session without a word this long is over
HERE = 20  # a player heard this lately is here now
CARD_EVERY = 60  # seconds between two cards for one player
CHANGED_AFTER = 20 * 3600  # a player's card again for one who had it before: when it looks otherwise or has another note ...
SAME_AFTER = 72 * 3600  # ... and when it does not (the letter may have been lost; the game passes over one it still has)
ASK_AGAIN = 5  # the seconds a player is told to wait; the game goes by its own five
USED_MAX = 4096
QUIET_WORK, WAITING_MAX, WAITING_FROM_ONE = 20, 64, 8  # login()'s costly looks a second while it is quiet; logins that wait for one, and from one address
BLOCKED_MAX = 1000

# --- who is kept out, and when (why these numbers: docs/port/avatar_sector.md "Who is kept out") ---
MINUTE, HOUR, DAY = 60, 3600, 86400
WINDOW = 10 * MINUTE  # what somebody does wrong is counted for this long
GUESSES = 20  # wrong passwords in a WINDOW from one address: it is blocked for an hour, then 4, 16, 24
HOLD = 120  # points in a WINDOW: a player with the password is held off for 10 minutes, then 40, 160, ... a day
LOGIN_POINTS, FLOOD_POINTS, BAD_CARD_POINTS = 1, 1, 6  # a login; a new question past the session's allowance; a card that is none
REMEMBERED = 7 * DAY  # after so long without another one the next block is a short one again
WATCHED_MAX = 4096  # addresses, and players, that are watched or kept out
OUTSIDE_AFTER = 30 * MINUTE  # nobody from outside the house so long after the start: the host is told, once
CLOCK_JUMP = HOUR  # the computer's clock was set, when it is this far from the time that has passed
WRITE_EVERY = 10
MET_MAX = 300  # so many a player is known to have met; the earliest are forgotten
ALL_HELLOS, ADDRESS_HELLOS, HOME_HELLOS = 5000, 200, 5000  # a second: from all, from one address, from one where players came from
GUESSES_A_DAY = 100  # and so many wrong passwords in a day, however slowly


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


PRIME = 2 ** 255 - 19


def x25519(secret, point):
    """RFC 7748's function of that name, for a lasting or a passing secret and somebody's public key. Python's numbers take a time that depends on
    them, so the ladder starts from a random multiple each time and nobody can measure the secret from one call to the next."""
    k = int.from_bytes(secret, "little") & ~(7 | 1 << 255) | 1 << 254
    x1 = (int.from_bytes(point, "little") & (1 << 255) - 1) % PRIME
    blind, blind3 = secrets.randbelow(PRIME - 1) + 1, secrets.randbelow(PRIME - 1) + 1
    x2, z2, x3, z3, swapped = blind, 0, x1 * blind3 % PRIME, blind3, 0
    for i in range(254, -1, -1):
        bit = k >> i & 1
        if bit != swapped:
            x2, z2, x3, z3 = x3, z3, x2, z2
        swapped = bit
        a, b = x2 + z2, x2 - z2
        aa, bb, da, cb = a * a % PRIME, b * b % PRIME, (x3 - z3) * a % PRIME, (x3 + z3) * b % PRIME
        e = aa - bb
        x2, z2, x3, z3 = aa * bb % PRIME, e * (aa + 121665 * e) % PRIME, (da + cb) ** 2 % PRIME, x1 * (da - cb) ** 2 % PRIME
    if swapped:
        x2, z2 = x3, z3
    return (x2 * pow(z2, PRIME - 2, PRIME) % PRIME).to_bytes(32, "little")


def public(secret):
    return x25519(secret, b"\x09" + bytes(31))


# A login in steps. Each key is made of the one before and of one more thing: the password, then what only the server's lasting key opens, then what only the
# player's proves, then two passing keys that are forgotten, so that a recording stays shut whatever becomes known later. (The order of Noise's IK, as in WireGuard.)

def gate(room, login):
    """Shows that the sender knows the password, for the price of two hashes: nothing that costs more is done for anybody else."""
    return digest(digest(room, b"gate"), login[:128])[:16]


def first_key(room, login, salt, server, shared):
    return digest(room, b"first", hashlib.sha256(login[:80] + salt + server).digest(), shared)


def second_key(first, login, shared):
    return digest(first, b"second", login[80:112], shared)


def session_keys(second, login, passing, shared, shared_lasting):
    session = digest(second, b"session", hashlib.sha256(login[:128]).digest(), passing, shared, shared_lasting)
    return Keys(session, b"c"), Keys(session, b"s")


def welcome(down, name, passing, status):
    packet = head(WELCOME, 88) + name + bytes(8) + passing + down.stream(bytes([status]) + bytes(15), 0)
    return packet + down.sign(packet)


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


def note(card):
    """The card's note, by a short number; nothing for none (a friend's letter then keeps the note it has)."""
    return hashlib.sha256(card[0x26:0x5C]).hexdigest()[:16] if any(card[0x26:0x5C]) else ""


def words(card, at, most):
    """A card's text for the host's screen: nothing in it that a terminal would obey."""
    return harmless(card[at:at + most * 2].decode("utf-16-le", "replace").split("\0")[0])


BLANK = set("\u115f\u1160\u2800\u3164\uffa0")  # letters by their class, and nothing to see


def harmless(text):
    """A "?" for what a terminal would obey, for what nobody sees, and for marks that are put onto other letters."""
    return "".join(c if c.isprintable() and c not in BLANK and unicodedata.category(c)[0] != "M" else "?" for c in text)


def plain(name):
    """Only letters that cannot be taken for others from another alphabet."""
    return all(" " <= c <= "~" and c != "?" for c in name)


def shape(name):
    """What plain letters look like at a glance."""
    return re.sub("rn", "m", re.sub("vv", "w", name.lower())).translate(str.maketrans("il|05", "111os")).replace(" ", "")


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

    def __init__(self, points, first, longest=DAY, most=WATCHED_MAX, a_day=0):
        self.points, self.first, self.longest, self.most, self.a_day = points, first, longest, most, a_day
        self.who = {}  # -> [points, since when, how many times kept out, until when, points in a day, since when]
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
            e = self.who[who] = [0, now, 0, 0.0, 0, now]
        if e[3] > now:
            return 0
        if now - e[1] >= WINDOW:
            e[0], e[1] = 0, now
        if now - e[5] >= DAY:
            e[4], e[5] = 0, now
        e[0] += points
        e[4] += points
        if e[0] < self.points and not (self.a_day and e[4] >= self.a_day):
            return 0
        times = e[2] + 1 if e[2] and now - e[3] < REMEMBERED else 1
        self.who[who] = [0, now, times, now + self.length(times), 0, now]
        self.dirty = True
        return self.length(times)

    def pardon(self, who):
        self.dirty |= who in self.who
        return self.who.pop(who, None) is not None

    def tidy(self, now):
        self.who = {k: e for k, e in self.who.items() if (now - e[3] < REMEMBERED if e[2] else now - (e[5] if self.a_day else e[1]) < (DAY if self.a_day else WINDOW))}
        if len(self.who) >= self.most:  # (a quarter at once, so that a flood does not sort the table for each of its packets)
            keep = sorted(self.who.items(), key=lambda i: (max(i[1][3] - now, 0), i[1][2], i[1][4], i[1][1]))[self.most // 4:]
            self.who = dict(keep)

    def kept(self, now, wall):
        """For the file: until when by the calendar, and how many times."""
        return {k: [int(wall + e[3] - now), e[2]] for k, e in self.who.items() if e[2]}

    def restore(self, kept, now, wall):
        """No longer than the block's own length, whatever the computer's clock says now or said then."""
        for k, (end, times) in list(kept.items())[:self.most]:
            self.who[k] = [0, now, times, now + min(end - wall, self.length(times)), 0, now]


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
        self.met = met or {}  # who -> [the look their card had, when, its note]
        self.next_card = 0.0  # (not kept)
        self.was = ""  # the name of one the host has blocked, whose card is gone
        self.leave(card)

    def leave(self, card):
        self.card, self.look, self.note = card, look(card) if card else None, note(card) if card else ""

    def name(self):
        """For the host's screen. The player has written it: at most ten characters, none that a terminal obeys."""
        return (words(self.card, 0x10, 10) if self.card else harmless(self.was[:10])).strip()


class BrokenFile(Exception):
    pass


class Book:
    """The one file with everything the server keeps. Written whole beside the old one, which it then replaces."""

    def __init__(self, path, wall=time.time):
        self.path, self.wall = path, wall
        self.salt, self.secret, self.room, self.players = secrets.token_bytes(16), secrets.token_bytes(32), "", {}
        self.dirty, self.outside = False, False  # somebody from outside the house has reached the server, now or once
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
                met = {str(k): [str(v[0]), float(v[1])] + [str(n) for n in v[2:3]] for k, v in p["met"].items()}
                if not all(map(math.isfinite, [float(p["seen"])] + [m[1] for m in met.values()])):
                    raise ValueError("time")
                self.players[who] = Player(str(p["key"]), float(p["seen"]), card, bool(p["blocked"]), met)
                self.players[who].was = str(p.get("was", ""))
            for p in self.players.values():
                for who, m in p.met.items():
                    if len(m) < 3:  # (written by a server before 1.3.2: taken for the note there is now)
                        m.append(self.players[who].note if who in self.players else "")
            self.outside = d.get("outside") is True
        except (OSError, ValueError, KeyError, TypeError, AttributeError, IndexError) as e:
            if isinstance(e, OSError):
                raise BrokenFile("The file with the cards can't be opened: %s\n%s" % (self.path, what_to_do(e, os.path.dirname(self.path))))
            raise BrokenFile("The file with the cards is damaged: %s\nIf you have a copy of it, put that back. If not, give the file another name and start the "
                             "server again: it begins with no cards, and each friend's card is back once they have been in Tag Mode." % self.path)

    def write(self):
        players = {who: {"key": p.key, "seen": int(p.seen), "card": p.card.hex() if p.card else "", "blocked": p.blocked, "was": p.was,
                         "met": {k: [v[0], int(v[1]), v[2]] for k, v in p.met.items()}} for who, p in self.players.items()}
        d = {"version": 1, "salt": self.salt.hex(), "secret": self.secret.hex(), "room": self.room, "outside": self.outside, "players": players}
        write_whole(self.path, d)
        self.dirty = False

    def name_of(self, key):
        """The id others see: the server's own number for the player, nothing of theirs. It stands where a DS has its MAC address."""
        raw = bytearray(digest(self.secret, b"player", key.encode())[:6])
        raw[0] = raw[0] & 0xFC | 2
        return raw.hex()

    def tag(self, who):
        p = self.players[who]
        return digest(self.secret, b"tag", who.encode(), p.look.encode(), p.note.encode())[:8]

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
        self.heard, self.counter, self.question, self.answer, self.tag, self.given = now, 0, None, None, bytes(8), None
        self.questions, self.repeats = Bucket(10, 2, now), Bucket(10, 2, now)


class Server:
    """answer() is all there is to a packet: bytes and where they came from in, the answer or None out. No socket in here."""

    def __init__(self, book, password, players=100, days=60, new_an_hour=10, log=print, clock=time.monotonic, shared=False, blocks=None, window=False, key=None):
        self.window = window  # somebody is looking: names and plain words instead of numbers for a log
        self.shared = shared  # everybody comes from one address (a container's), so an address says nothing about who it is
        self.book, self.limit, self.days, self.write_line, self.clock = book, players, days, log, clock
        self.room = room_key(password, book.salt)
        self.key = key or secrets.token_bytes(32)  # the lasting one, by which games know this server again
        self.public = public(self.key)
        self.boot = secrets.token_bytes(32)
        now = self.clock()
        self.sessions = {}  # name (8 bytes) -> Session: at most one a player
        self.used = {}  # a CHALLENGE's cookie that logged in -> (until, address, the answer): once each
        # HELLO, by address and port, by address, and all: anybody can send it in anybody's name, so nobody is blocked for it
        self.hellos, self.address_hellos = Allowance(30, 3, 65536), Allowance(ADDRESS_HELLOS, ADDRESS_HELLOS, 65536)
        self.home_hellos = Allowance(HOME_HELLOS, HOME_HELLOS)
        self.all_hellos = Bucket(ALL_HELLOS, ALL_HELLOS, now)
        self.homes = {}  # addresses players were let in from: the limit for all is not theirs
        self.tries = Allowance(6, 0.5, 65536)  # LOGINs with one cookie
        # Logins cost the server some milliseconds each: so many for each address and for all together. One that players came from has more, and its own only.
        self.logins, self.home_logins, self.all_logins = Allowance(100, 40) if shared else Allowance(20, 4), Allowance(60, 20), Bucket(100, 40, now)
        # Right passwords met with silence for the moment (`login`): looked at one by one, at a pace that nobody's guesses change.
        self.waiting, self.quiet_work = {}, Bucket(QUIET_WORK, QUIET_WORK, now)
        self.guessers, self.held = Watch(GUESSES, HOUR, a_day=GUESSES_A_DAY), Watch(HOLD, 10 * MINUTE)
        self.all_wrong = Bucket(100, 1 / 10, now) if shared else Bucket(300, 1 / 2, now)
        self.guessing = False  # so many that players who are new have to wait
        self.wrong_before = {}  # the last wrong LOGINs: a game says each six times
        self.new = Allowance(new_an_hour * (2 if shared else 1), new_an_hour / 3600)  # shared: for all together, so twice as many at once
        self.lines, self.left_out = Bucket(200, 1, now), 0
        self.counts = dict.fromkeys(("turned away", "wrong passwords", "from blocked addresses", "from players held off", "over a limit", "errors"), 0)
        self.begun, self.told_outside = now, False
        self.swept, self.looked, self.calendar = now, now, book.wall()
        self.blocks = blocks or Blocks("")
        self.guessers.restore(self.blocks.addresses, now, book.wall())
        self.held.restore(self.blocks.players, now, book.wall())

    def call(self, who):
        p = self.book.players.get(who)
        return p and p.name() or "A player without a name"

    def log(self, text, weighty=False, plain=None):
        """200 at once and 60 a minute, whatever happens; the others are counted. What tells of a block has the last of it.
        `plain` is what a window shows; the log has no names in it."""
        if self.window and plain is not None:
            text = plain
        if not text:
            return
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
        # An address players came from has far more room, and room of its own: somebody who writes it on their packets has to send thousands a second to be in a friend's way.
        ip = address[0]
        if not (self.hellos.take("%s %d" % address, now) and (self.home_hellos.take(ip, now) if ip in self.homes
                                                             else (self.shared or self.address_hellos.take(ip, now)) and self.all_hellos.take(now))):
            self.counts["over a limit"] += 1
            return None
        if not self.book.outside and not self.shared and from_outside(address[0]):
            self.book.outside = self.book.dirty = True
            self.log("the first packet from outside the home network", True, "Somebody from outside your home has reached the server. The port forwarding works!")
        nonce, stamp = data[8:24], struct.pack("<I", int(now) & 0xFFFFFFFF)
        return head(CHALLENGE, 96) + nonce + stamp + bytes(4) + self.cookie(address, nonce, stamp) + self.book.salt + self.public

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
        # From a blocked address, or while very many passwords are tried, a right one is met with the same silence as a wrong one, or guessing would go on; but
        # not from who has been here before: guessing does not lock those out, not even from the same address (a flood still can, while it lasts).
        blocked = not self.shared and self.guessers.left(address[0], now) > 0
        quiet = blocked or not self.all_wrong.any(now)
        right = hmac.compare_digest(gate(self.room, data), data[128:])
        if not right:
            self.wrong(data, address, now, blocked)
        if quiet:
            return self.quietly(data, address, now, right)
        if not right:
            return None
        if not self.may_cost(address[0], now):
            self.counts["over a limit"] += 1
            return None
        return self.let_in(data, address, now)

    def quietly(self, data, address, now, right):
        """Who asks here must not learn from the time it takes whether the password was right, and must not use up what a friend's login needs. So a right one
        waits, and each LOGIN, right or wrong, brings about one costly look as long as there are any left this second: at the login that has waited longest,
        or at nothing. A friend's game says its LOGIN again after a second, and finds the answer."""
        if right and data[32:48] not in self.waiting:
            if len(self.waiting) < WAITING_MAX and sum(a[0] == address[0] for _, a in self.waiting.values()) < WAITING_FROM_ONE:
                self.waiting[data[32:48]] = data, address
            else:
                self.counts["over a limit"] += 1
        if not self.quiet_work.take(now):
            return None
        while self.waiting:
            cookie = next(iter(self.waiting))
            question, whose = self.waiting.pop(cookie)
            if cookie not in self.used and (int(now) - struct.unpack("<I", question[24:28])[0]) & 0xFFFFFFFF <= COOKIE_LASTS:
                reply = self.let_in(question, whose, now, only_known=True)
                return reply if question == data and whose == address else None
        x25519(self.key, data[48:80])
        return None

    def let_in(self, data, address, now, only_known=False):
        """The costly part, for who knows the password: whose login it is, and the answer."""
        cookie = data[32:48]
        shared = x25519(self.key, data[48:80])
        first = first_key(self.room, data, self.book.salt, self.public, shared)
        player = Keys(first, b"c").stream(data[80:112], 0)
        key = player.hex()
        if only_known and self.book.name_of(key) not in self.book.players:
            self.counts["from blocked addresses" if not self.shared and self.guessers.left(address[0], now) > 0 else "over a limit"] += 1  # (somebody new)
            return None
        shared_lasting = x25519(self.key, player)
        second = second_key(first, data, shared_lasting)
        if not any(shared) or not any(shared_lasting) or not hmac.compare_digest(Keys(second, b"c").sign(data[:112]), data[112:128]):
            self.counts["turned away"] += 1  # (the password, but not the player's own key)
            return None
        status, who = self.admit(key, address, now)
        passing = secrets.token_bytes(32)
        passing_public = public(passing)
        up, down = session_keys(second, data, passing_public, x25519(passing, data[48:80]), x25519(passing, player))
        reply = welcome(down, cookie[:8], passing_public, status)
        self.used[cookie] = (now + COOKIE_LASTS + 2, address, data, reply)
        if status == OK:
            again = [s for s in self.sessions.values() if s.who == who]
            for s in again:
                del self.sessions[s.name]
            self.sessions[cookie[:8]] = Session(cookie[:8], address, who, up, down, now)
            if not self.shared:
                self.homes.pop(address[0], None)
                self.homes[address[0]] = True
                if len(self.homes) > 1024:
                    del self.homes[next(iter(self.homes))]
            known = self.book.players[who].card
            self.log("player %s is here (%s:%d)" % ((who,) + address), plain="" if again else "%s is here." % (self.call(who) if known else "Somebody new"))
        return reply

    def may_cost(self, ip, now):
        return self.home_logins.take(ip, now) if ip in self.homes else self.logins.take(ip, now) and self.all_logins.take(now)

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
            self.log("very many wrong passwords: until that stops, only players who were here before get in", True,
                     "Very many wrong passwords are coming in. Until that stops, only friends who were here before get in.")
        if not self.shared:
            seconds = self.guessers.strike(address[0], now)
            if seconds:
                self.log("%s is blocked for %s: too many wrong passwords" % (address[0], how_long(seconds)), True,
                         "Blocked an address for %s after too many wrong passwords: %s" % (how_long(seconds), address[0]))

    def misbehaved(self, who, points, what, now):
        """A player with the password, proven by a packet nobody else can have made. Whether that was once too often."""
        seconds = self.held.strike(who, now, points)
        if seconds:
            for s in [s for s in self.sessions.values() if s.who == who]:
                del self.sessions[s.name]
            self.log("player %s is held off for %s: %s" % (who, how_long(seconds), what), True,
                     "%s has to wait %s: %s." % (self.call(who), how_long(seconds), what))
        return seconds > 0

    def admit(self, key, address, now):
        who = self.book.name_of(key)
        p = self.book.players.get(who)
        if p and p.blocked:
            self.log("player %s is blocked and was turned away (%s:%d)" % ((who,) + address), plain="%s wanted to come in, but you blocked them." % self.call(who))
            return BLOCKED, who
        if self.held.left(who, now):
            self.counts["from players held off"] += 1
            return FULL, who  # (the game asks again after a minute, then after five)
        if not p:
            if self.count() >= self.limit:
                self.sweep_old()
            if self.count() >= self.limit:
                self.log("the server is full: a new player was turned away (%s:%d)" % address,
                         plain="Somebody new wanted to come in, but all %d places are taken. The settings file says how many there are." % self.limit)
                return FULL, who
            if not self.new.take("" if self.shared else address[0], now):
                self.log("too many new players %s in an hour (%s:%d)" % (("" if self.shared else "from one address",) + address),
                         plain="Too many new players came%s within an hour. The next one has to wait a little." % ("" if self.shared else " from one address (%s)" % address[0]))
                return FULL, who
        if self.misbehaved(who, LOGIN_POINTS, "came in over and over", now):  # (a refusal does not count: it is asked for again when it was lost)
            return FULL, who
        if not p:
            p = self.book.players[who] = Player(key, 0)
            self.log("player %s is new" % who, plain="")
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
            name = self.call(s.who)
            self.book.remove(s.who)
            # (the session stays a moment without its player, in case the answer is lost)
            self.log("player %s had their card deleted" % s.who, plain="%s took their card back." % name)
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
            if self.window and not me.card:
                self.log("", plain="%s left a first card." % (words(card, 0x10, 10).strip() or "Somebody"))
            me.leave(card)
            self.book.dirty = True
        here = {o.who for o in self.sessions.values() if o.who != s.who and now - o.heard < HERE}
        reply = bytes([status, 0, min(len(here), 255), ASK_AGAIN]) + bytes(4)
        whose = self.choose(s.who, here) if plain[8] == 1 and me.card and now >= me.next_card else None
        if whose is None:
            return reply + bytes(8 + CARD)
        p = self.book.players[whose]
        card, s.given = bytearray(p.card), (self.book.tag(whose), whose, p.look, p.note)
        card[0x5E:0x64] = bytes.fromhex(whose)
        return bytes([status, 1]) + reply[2:] + s.given[0] + bytes(card)

    def choose(self, who, here):
        """Whose card comes next: none that looks like one they had in the last days, or like their own, unless the same player has
        written another note since (the game puts it into the letter it has); nobody twice a day.
        Those who are here first, then those never met, then the latest visitor."""
        me, now = self.book.players[who], self.book.wall()
        looks = {m[0] for m in me.met.values() if now - m[1] < SAME_AFTER} | {me.look}
        best = None
        for other, p in self.book.players.items():
            if other == who or p.blocked or not p.card:
                continue
            met = me.met.get(other)
            renewed = met and met[0] == p.look != me.look and p.note not in ("", met[2])
            if p.look in looks and not renewed:
                continue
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
        given = s.given
        if not given or given[0] != tag:  # (said again after a new login)
            given = next(((tag, o, p.look, p.note) for o, p in self.book.players.items() if p.card and o != who and self.book.tag(o) == tag), None)
        if not given or given[1] not in self.book.players:
            return
        # (as it was handed over: its player may have changed it since)
        other, before, wall = given[1], me.met.get(given[1]), self.book.wall()
        if before and before[0] == given[2] and before[2] == given[3] and wall - before[1] < SAME_AFTER:
            return
        me.met[other] = [given[2], wall, given[3]]
        if len(me.met) > MET_MAX:
            del me.met[min(me.met, key=lambda k: me.met[k][1])]
        me.next_card = now + CARD_EVERY
        self.book.dirty = True
        self.log("player %s met %s" % (who, other), plain="%s has got %s's card." % (self.call(who), self.call(other)))

    def end(self, s, why):
        self.sessions.pop(s.name, None)
        if s.who in self.book.players:
            self.book.dirty = True
            self.log("player %s %s" % (s.who, why), plain="%s has left." % self.call(s.who))

    def sweep_old(self):
        for who in self.book.expire(self.days):
            self.log("player %s was not here for %d days: card deleted" % (who, self.days), plain="A card was deleted: its player has not been here for %d days." % self.days)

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
            self.log("the wrong passwords have stopped: new players get in again", True, "The wrong passwords have stopped. New players get in again.")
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
            if self.window and not self.book.outside and not self.shared and not self.told_outside and now - self.begun >= OUTSIDE_AFTER:
                self.told_outside = True
                self.log("", plain="Nobody from outside your home has reached the server so far. That's fine if no friend has tried yet. If one has, look at the port forwarding "
                         "in your router again (type info), and at this computer's firewall.")
            if any(self.counts.values()) and not self.window:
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
        """The host's delete, block and unblock, of a player's ID or, for unblock, an internet address."""
        if command == "unblock" and is_address(who):
            done = self.guessers.pardon(who)
            self.log("unblock %s: %s" % (who, "done" if done else "it is not blocked"), True, "%s %s." % (who, "may try again" if done else "is not blocked"))
            return
        name = self.call(who)
        pardoned = command == "unblock" and self.held.pardon(who)
        p = self.book.players.get(who)
        if pardoned and not (p and p.blocked):
            self.log("unblock %s: done" % who, True, "%s may come in again." % name)
            return
        if not p:
            self.log("%s: there is no player %s" % (command, who), True, "There is no player %s here." % who)
            return
        if command == "block" and (p.blocked or sum(o.blocked for o in self.book.players.values()) >= BLOCKED_MAX) or command == "delete" and p.blocked or command == "unblock" and not p.blocked:
            self.log("%s %s: nothing to do" % (command, who), True, "%s is %sblocked, so there's nothing to do." % (name, "" if p.blocked else "not "))
            return
        for s in [s for s in self.sessions.values() if s.who == who]:
            del self.sessions[s.name]
        key, was = p.key, p.name()
        self.book.remove(who)
        if command == "block":
            p = self.book.players[who] = Player(key, self.book.wall(), blocked=True)
            p.was = was
        self.log("%s %s: done" % (command, who), True, {"block": "%s is blocked, and their card is deleted.", "delete": "%s's card is deleted. It comes back if they do.",
                                                       "unblock": "%s may come in again."}[command] % name)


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


class Printer:
    """Writes to the window or the log from a thread of its own. A window can stand still (Ctrl+S, a click into it on Windows, a full pipe), and
    nobody's game may wait for that: so many lines are kept until it goes on, and those beyond are counted."""

    def __init__(self, write, most=1000):
        self.write, self.lines, self.lost = write, queue.Queue(most), 0
        self.thread = threading.Thread(target=self.work, daemon=True)
        self.thread.start()

    def say(self, text):
        try:
            self.lines.put_nowait(text)
        except queue.Full:
            self.lost += 1

    def work(self):
        while True:
            text = self.lines.get()
            if text is None:
                return
            lost, self.lost = self.lost, 0
            try:
                self.write("%s\n%s" % (text, "(%d lines are missing here)\n" % lost if lost else ""))
            except (OSError, ValueError):
                pass  # (the window is gone, or nobody reads any more: the server goes on, or is about to stop)

    def end(self, seconds=2):
        """What is still to be written, unless the window stands still."""
        try:
            self.lines.put_nowait(None)
        except queue.Full:
            return
        self.thread.join(seconds)


printer = None  # while the server runs


def write_out(text):
    """Past Python's own buffer, whose lock would hold up the program's end."""
    if not sys.stdout:
        return  # (Windows' pythonw has none)
    data = memoryview(text.encode(getattr(sys.stdout, "encoding", None) or "utf-8", "replace"))
    raw = getattr(sys.stdout.buffer, "raw", sys.stdout.buffer)  # (python -u, PYTHONUNBUFFERED: there is no such buffer)
    while data:
        data = data[raw.write(data) or 0:]


def say(text):
    if printer:
        printer.say(str(text))
    else:
        print(text, flush=True)


def stamp_log(text):
    say(time.strftime("%Y-%m-%d %H:%M:%S ") + text)


def window_log(text):
    say(time.strftime("%H:%M  ") + text)


class Trouble(Exception):
    """Something the host has to do; the text says what."""


def what_to_do(e, folder):
    """An error of the system in plain words."""
    if e.errno in (errno.EACCES, errno.EPERM, errno.EROFS):
        return "This account may not write there. Put the server into a folder of your own, inside your user folder, and start it from there: %s" % (folder or ".")
    if e.errno in (errno.ENOSPC, errno.EDQUOT if hasattr(errno, "EDQUOT") else -1):
        return "The disk is full. Make some room and start the server again."
    return "The computer says: %s." % (e.strerror or "it did not work")


COMMON = """password passwort passw pass word secret letmein welcome admin administrator login master guest user test hello iloveyou love
princess dragon tiger lion eagle wolf bear horse monkey shadow sunshine football baseball basketball soccer hockey superman batman pokemon nintendo playstation
sony vita psvita game gamer games player server changeme default abc qwerty qwertz azerty asdf trustno whatever freedom computer internet summer winter spring
autumn monday friday sunday january december michael michelle jordan charlie ashley daniel jessica jennifer thomas robert andrew matthew joshua anthony william
christopher alexander elizabeth nicole samantha killer starwars minecraft liverpool arsenal chelsea barcelona chocolate butterfly purple orange yellow
flower diamond money cheese cookie banana pepper ginger metallica kingdom hearts heart recoded coded khrevita tag mode tagmode sora riku kairi roxas axel
xion ventus terra aqua donald goofy mickey keyblade heartless nobody organization disney friends friend family room house home my the our""".split()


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
    if len(password) < 16 and re.fullmatch(r"[\W\d_]*[^\W\d_]+[\W\d_]*", password) and not re.fullmatch("([a-z2-9]{4}-){2}[a-z2-9]{4}", password):
        return "it looks like one word" + (" with something before or after it" if not password.isalpha() else "")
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


def warnings(password, folder, windows=os.name == "nt", home=None, root=None, window=False):
    """What the host should know as the server starts."""
    why = weakness(password)
    if why:
        yield "THE ROOM PASSWORD IS EASY TO GUESS: %s. The server works with it, but strangers could get in. %s Put that into the settings file and tell your friends." % (
            why, "Here is a good one: %s" % make_password() if window else '"python3 khrevita_tag_server.py password" makes up a good one.')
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


def settings(path, args):
    fix = "\nCorrect it and start the server again. Or delete the file: then the server makes a new one, with a new password."
    try:
        if not os.path.exists(path):
            with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w", encoding="utf-8") as f:
                f.write(SETTINGS % (make_password(), PORT))
            say("Made %s, with a new password in it." % path)
        with open(path, encoding="utf-8-sig") as f:
            text = f.read()
    except OSError as e:
        raise Trouble("The settings file can't be opened: %s\n%s" % (path, what_to_do(e, os.path.dirname(path))))
    except UnicodeDecodeError:
        raise Trouble("The settings file is not a text file any more: %s%s" % (path, fix))
    c = configparser.RawConfigParser(strict=False)
    try:
        c.read_string(text)
        s = c["server"]
    except (configparser.Error, KeyError):
        raise Trouble("The settings file is not as the server needs it: %s\nThere has to be a line [server], and below it lines like port = %d.%s" % (path, PORT, fix))
    password, numbers = s.get("password", "").strip(), []
    for name, usual, low, high in (("port", PORT, 1, 65535), ("players", 100, 2, 1000), ("days", 60, 1, 3650), ("new_an_hour", 10, 1, 10000)):
        value = str(args.port) if name == "port" and args.port else s.get(name, str(usual)).strip()
        if not re.fullmatch("[0-9]{1,9}", value) or not low <= int(value) <= high:
            raise Trouble("In the settings file %s, %s has to be a number from %d to %d.%s" % (path, name, low, high, fix))
        numbers.append(int(value))
    if not 8 <= len(password) or len(password.encode()) > 63:
        raise Trouble("In the settings file %s, the password has to have 8 to 63 characters.%s" % (path, fix))
    return tuple([password] + numbers)


def open_book(path, password):
    """The cards that go with this password. Those of another are put aside, each time under a new name, and taken back when their password is."""
    def room(book):
        return hashlib.sha256(b"khTS which room" + room_key(password, book.salt)).hexdigest()
    book = Book(path)
    if book.room and book.room != room(book):
        if book.players:
            aside = next(name for name in (path + ".old" + (str(n) if n > 1 else "") for n in itertools.count(1)) if not os.path.lexists(name))
            os.replace(path, aside)
            say("The password is another one, so everybody starts anew. The cards that were here are kept in %s." % aside)
        book = Book("")
        for name in put_aside(path):
            try:
                old = Book(name)
            except BrokenFile:
                continue
            if old.players and old.room == room(old):
                os.replace(name, path)
                say("This password was used before: its cards are back.")
                book = old
                break
        book.path = path
    book.room = room(book)
    book.write()
    return book


def open_key(path, players):
    """The server's lasting key, made at the first start. It is worth as much as the password: who has it can pass for this server."""
    try:
        with open(path, encoding="utf-8") as f:
            key = bytes.fromhex(json.loads(f.read(1000))["key"])
        if len(key) != 32:
            raise ValueError("size")
        return key
    except FileNotFoundError:
        pass
    except OSError as e:
        raise Trouble("The server's key can't be read: %s\n%s" % (path, what_to_do(e, os.path.dirname(path))))
    except (ValueError, KeyError, TypeError, RecursionError):
        raise Trouble("The file with the server's key is damaged: %s\nIf you have a copy of it, put that back. If not, delete it and start the server again. It makes a new key, "
                      "and each friend's game will say that this is another server until they choose \"Trust the server anew\"." % path)
    if players:
        say("The server's key is gone, so it made a new one. Friends' games will say that this is another server until they choose \"Trust the server anew\".")
    key = secrets.token_bytes(32)
    write_whole(path, {"about": "The key of this Tag Mode server. Show it to nobody, and copy it along when the server moves to another computer.", "key": key.hex()})
    return key


def put_aside(path):
    """The files with other passwords' cards, the latest first. (Each costs a hundredth of a second to try.)"""
    folder, name = os.path.split(path)
    found = [os.path.join(folder, f) for f in os.listdir(folder or ".") if re.fullmatch(re.escape(name) + r"\.old[0-9]*", f)]
    return sorted(found, key=lambda f: -os.path.getmtime(f))[:100]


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


def from_outside(ip):
    """Not this computer's, nor one of a home network, a VPN or a provider's own (100.64 to 100.127)."""
    a = ipaddress.IPv4Address(ip)
    return a.is_global and not a.is_multicast


def own_address(bound="0.0.0.0"):
    """This computer's address in the house, or None. Nothing is sent: the system is only asked which way it would send."""
    if bound != "0.0.0.0":
        return bound
    found = []
    for to in ("192.168.255.254", "10.255.255.254", "172.31.255.254", "192.0.2.1"):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            try:
                s.connect((to, 9))
                found.append(s.getsockname()[0])
            except OSError:
                pass
    usual = max(set(found), key=lambda ip: (found[-1] == ip, found.count(ip))) if found else None  # the way out to the internet
    homes = [ip for ip in [usual] + found if ip and re.match(r"192\.168\.|10\.|172\.(1[6-9]|2\d|3[01])\.", ip)]
    return homes[0] if homes else usual if usual and not usual.startswith("127.") else None


def introduction(password, port, address):
    """What a host needs, for somebody who has never done this."""
    more = "" if port == PORT else ":%d" % port
    here = address or "this computer's address in your network"
    lines = ["", "The Tag Mode server is running. Keep this window open.", "", "  Room password        %s" % password]
    if address and from_outside(address):
        lines += ["  Address              %s%s" % (address, more), "",
                  "This computer is on the internet directly, so there's nothing to forward in a router.", "Its firewall has to let UDP port %d in." % port]
    else:
        lines += ["  Address at home      %s%s" % (here, more), "  Address for friends  your public address%s (search the web for \"what is my IP\")" % (more and ", then " + more), "",
                  "To do once, so that friends can reach you: in your router's settings, look for", "\"port forwarding\" and forward UDP port %d to %s." % (port, here)]
    return lines + ["", "Give the password only to people you know. In the game: Start + Select > Extras > Tag Mode online.", "Type help and press Enter to see what you can do here, or stop to end it.", ""]


HELP = """
  list           who has a card here
  block NAME     delete a player's card and keep them out
  unblock NAME   let them in again (or an internet address)
  blocks         who is kept out at the moment
  delete NAME    delete a player's card; it comes back if they do
  info           the password and the addresses again
  stop           end the server (no cards are lost)

NAME is a name or an ID, as list shows them.
"""


def choose_one(command, wanted, book):
    """The ID or address an order is for. Trouble: it is not clear. A name counts only when nobody else's could be mistaken for it:
    a player can call themselves what they like, also with letters that only look like a friend's."""
    if not wanted:
        raise Trouble("Who? Type %s and a name or an ID, like: %s Kairi" % (command, command))
    if command == "unblock" and is_address(wanted) or is_id(wanted):  # (the server may know an ID that the file has not yet)
        return wanted
    named = {who: p.name() for who, p in book.players.items() if p.name()}
    ids = [who for who, name in named.items() if name.casefold() == wanted.casefold()]
    if not ids:
        raise Trouble("There is no player \"%s\" here. Type %s to see who there is." % (harmless(wanted[:40]), "blocks" if command == "unblock" else "list"))
    alike = [who for who, name in named.items() if who in ids or shape(name) == shape(wanted) or not plain(name) or not plain(wanted)]
    if len(alike) > 1:
        shown = "\n".join("  %s  %-10s  %s" % (who, named[who], about(book.players[who])) for who in sorted(alike, key=lambda w: (w not in ids, named[w]))[:20])
        raise Trouble("Other names here are the same or can look the same. Which one is it? Look at the message and type %s with the ID:\n%s" % (command, shown))
    return ids[0]


def about(p):
    return "(you blocked them)" if p.blocked else words(p.card, 0x26, 26) if p.card else "(no card yet)"


def typed(server, line, info):
    """What the host types into the window. True: stop."""
    command, _, rest = line.strip().partition(" ")
    command, rest = command.lower(), rest.strip().strip('"')
    if command in ("stop", "quit", "exit"):
        return True
    if command == "list":
        show(server.book, {s.who for s in server.sessions.values()})
    elif command == "blocks":
        now, wall = server.clock(), server.book.wall()
        show_blocks(server.guessers.kept(now, wall), server.held.kept(now, wall), server.book, wall)
    elif command == "info":
        say("\n".join(info))
    elif command in ("delete", "block", "unblock"):
        try:
            server.do(command, choose_one(command, rest, server.book))
        except Trouble as e:
            say(e)
    elif command:
        say(HELP if command in ("help", "?") else "\"%s\" is nothing I know. Type help to see what there is." % harmless(command[:40]))
    return False


def read_window(lines):
    """A thread's: what is typed, line by line. (Not through sys.stdin: a program cannot end while a thread waits in there.)"""
    rest = b""
    while True:
        try:
            data = sys.stdin.buffer.raw.read(1024)
        except (OSError, ValueError, AttributeError):
            return
        if not data:
            return
        whole = (rest + data).split(b"\n")
        rest = whole.pop()[-1024:]
        for line in whole:
            lines.put(line.decode("utf-8", "replace"))


def when_told_to_stop(stop, stopped):
    """Ctrl+C, the system's end, and the window closed: the server's loop ends by itself and writes the cards."""
    for name in ("SIGINT", "SIGTERM", "SIGHUP", "SIGBREAK"):
        n = getattr(signal, name, None)
        if n is not None and signal.getsignal(n) != signal.SIG_IGN:  # (nohup)
            signal.signal(n, lambda *_: stop.set())
    if hasattr(signal, "SIGTTIN"):
        signal.signal(signal.SIGTTIN, signal.SIG_IGN)  # (sent to the background later: it goes on, and hears nothing typed)
    if os.name == "nt":  # a closed window, a logoff or the computer's end: Windows waits for this call to come back, some seconds at most
        import ctypes

        def closing(event):
            if event not in (2, 5, 6):
                return False
            stop.set()
            stopped.wait(4)
            return True
        when_told_to_stop.kept = ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_uint)(closing)  # (kept, or it would be gone when it is called)
        ctypes.windll.kernel32.SetConsoleCtrlHandler(when_told_to_stop.kept, 1)


def open_port(bind, port, ini):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.bind((bind, port))
    except OSError as e:
        sock.close()
        if e.errno in (errno.EADDRINUSE, 10048):
            raise Trouble("UDP port %d is taken by another program. Most likely the server is running already, in another window: one is enough.\n"
                          "If not, choose another port in %s, like 27261. Then forward that one, and friends add :27261 to the address." % (port, ini))
        if e.errno in (errno.EADDRNOTAVAIL, 10049):
            raise Trouble("This computer does not have the address %s. Leave --bind away, or give the address it has now." % bind)
        if e.errno in (errno.EACCES, errno.EPERM, 10013):
            raise Trouble("This computer does not let the server have UDP port %d. Choose another in %s, above 1024, like 27261." % (port, ini))
        raise Trouble("UDP port %d can't be opened. The computer says: %s." % (port, e.strerror))
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)  # (more room for a friend's packet beside a flood)
    except OSError:
        pass
    sock.setblocking(False)
    return sock


def watched():
    """Whether somebody looks at this and can type: a window, and not in its background."""
    try:
        return (all(s is not None and s.isatty() for s in (sys.stdin, sys.stdout))
                and (not hasattr(os, "tcgetpgrp") or os.tcgetpgrp(sys.stdin.fileno()) == os.getpgrp()))
    except (OSError, ValueError):
        return False


def run(args, files):
    global printer
    if sys.stdout:
        sys.stdout.flush()
    printer = Printer(write_out)
    try:
        serve(args, files, watched())
    finally:
        printer.end()
        printer = None


def serve(args, files, window):
    log = window_log if window else stamp_log
    password, port, players, days, new = settings(files["settings"], args)
    sock = open_port(args.bind, port, files["settings"])  # (first of all: a second server must not touch the first one's files)
    notes = [(line, True) for line in warnings(password, args.dir, window=window)]
    notes += [(line, False) for line in map(exposed, [files["settings"], files["book"], files["blocks"], files["key"]] + put_aside(files["book"])) if line]
    try:
        book = open_book(files["book"], password)
        key = open_key(files["key"], book.players)
    except OSError as e:
        raise Trouble("The server's files can't be written to %s\n%s" % (args.dir, what_to_do(e, args.dir)))
    server = Server(book, password, players, days, new, log=log, clock=lambda: time.monotonic() * args.test_speed, shared=args.shared,
                    blocks=open_blocks(files["blocks"], log), window=window, key=key)
    keeper = Keeper(server, log)
    stop, stopped, lines = threading.Event(), threading.Event(), queue.Queue(100)
    when_told_to_stop(stop, stopped)
    info = introduction(password, port, None if args.shared else own_address(args.bind))
    if window:
        say("\n".join(info))
        threading.Thread(target=read_window, args=(lines,), daemon=True).start()
    for line, warning in notes:
        log("WARNING: " + line if warning else line)
    if not window:
        log("listening on UDP port %d; %d of %d players; the room password is in %s" % (port, server.count(), players, files["settings"]))
    last = 0.0
    try:
        while not stop.is_set():
            select.select([sock], [], [], 0.2)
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
            while not lines.empty():
                if typed(server, lines.get(), info):
                    stop.set()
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
        stopped.set()
        log("Stopped. The cards are kept for the next start." if window else "stopped")


def last_line(e):
    at = e.__traceback__
    while at.tb_next:
        at = at.tb_next
    return at.tb_lineno


def show(book, here=()):
    if not book.players:
        say("Nobody has a card here yet.")
        return
    odd = False
    say("%-11s  %-16s  %-12s  %s" % ("name", "last here", "ID", "message"))
    for who, p in sorted(book.players.items(), key=lambda i: -i[1].seen):
        odd = odd or not plain(p.name())
        say("%-11s  %-16s  %-12s  %s" % ((p.name() or "-") + ("" if plain(p.name()) else "*"), "here now" if who in here else clock_text(p.seen), who, about(p)))
    if odd:
        say("* has other letters than plain English ones. They can look like another player's name: go by the ID.")


def clock_text(t):
    try:
        return time.strftime("%Y-%m-%d %H:%M", time.localtime(t))
    except (OverflowError, ValueError, OSError):
        return "?"


def show_blocks(addresses, players, book, now):
    def name(who):
        p = book.players.get(who) if book else None
        return "%s %s" % (who, p.name() if p else "")
    rows = [(who, clock_text(end), "wrong passwords") for who, (end, _) in addresses.items() if end > now]
    rows += [(name(who), clock_text(end), "asked far too much") for who, (end, _) in players.items() if end > now]
    rows += [(name(who), "you unblock them", "you blocked them") for who, p in (book.players.items() if book else ()) if p.blocked]
    if not rows:
        say("Nobody is blocked.")
        return
    say("%-23s  %-16s  %s" % ("who", "until", "why"))
    for row in rows:
        say("%-23s  %-16s  %s" % row)


def wait_for_enter():
    """A window that a double click has opened closes with the program: not before the message is read."""
    if os.name == "nt" and watched():
        try:
            input("\nPress Enter to close this window.")
        except (EOFError, KeyboardInterrupt, OSError):
            pass


def main(argv=None):
    try:
        return start(argv)
    except (Trouble, BrokenFile) as e:
        text = str(e)
    except OSError as e:
        text = "Something could not be read or written%s.\n%s" % (": %s" % e.filename if e.filename else "", what_to_do(e, ""))
    except Exception as e:  # noqa: BLE001 (somebody who has double-clicked would see a window flash by)
        text = "The server has a mistake in it and had to stop. Please tell khReVita's makers this: %s in line %d (%s)" % (type(e).__name__, last_line(e), e)
    print("\n" + text, file=sys.stderr)
    wait_for_enter()
    return 1


def start(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", nargs="?", default="run", choices=["run", "list", "delete", "block", "unblock", "blocks", "password"])
    ap.add_argument("name", nargs="*", help="a player's name or ID, as list shows them; for unblock also an internet address")
    ap.add_argument("--dir", default=os.path.dirname(os.path.abspath(__file__)), help="where the settings and the cards are (default: beside this file)")
    ap.add_argument("--port", type=int, help="the UDP port, instead of the settings file's")
    ap.add_argument("--bind", default="0.0.0.0", help="the address of this computer to listen on (default: all of them)")
    ap.add_argument("--shared", action="store_true", help="all players come from one address, as in a container: do not count by address what would hurt them all")
    ap.add_argument("--test-speed", type=float, default=1.0, help=argparse.SUPPRESS)  # tools/tagservertest.py's: its minutes are shorter
    args = ap.parse_args(argv)
    files = {k: os.path.join(args.dir, "khrevita_tag_server." + v) for k, v in (("settings", "ini"), ("book", "json"), ("orders", "todo"), ("blocks", "blocks.json"), ("key", "key"))}
    for out in (sys.stdout, sys.stderr):
        if hasattr(out, "reconfigure"):
            out.reconfigure(errors="replace")  # (a name in letters this terminal does not have)
    if args.command == "run":
        run(args, files)
        return 0
    if args.command == "password":
        print(make_password())
        return 0
    book, blocks = Book(files["book"]) if os.path.exists(files["book"]) else Book(""), Blocks(files["blocks"])
    if args.command == "list":
        show(book)
    elif args.command == "blocks":
        show_blocks(blocks.addresses, blocks.players, book, time.time())
    else:
        who = choose_one(args.command, " ".join(args.name), book)
        with open(files["orders"], "a", encoding="utf-8") as f:
            f.write("%s %s\n" % (args.command, who))
        print("The server does it within some seconds, or as it next starts.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
