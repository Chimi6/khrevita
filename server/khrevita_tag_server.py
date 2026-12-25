#!/usr/bin/env python3
"""khReVita's Tag Mode server: friends who are not in the same house swap their avatar cards over it.

    python3 khrevita_tag_server.py            start it (the first start makes the settings file and a password)
    python3 khrevita_tag_server.py list       who has a card here
    python3 khrevita_tag_server.py delete ID  delete a player's card (it comes back if they do)
    python3 khrevita_tag_server.py block ID   delete it and never let that player in again
    python3 khrevita_tag_server.py unblock ID

It keeps the latest card of each player and hands each player the others', so two players need not be there at the same
moment. One file, Python 3.8 or newer and nothing else; Linux, Windows, macOS, a Raspberry Pi. It listens on one UDP port
(27260), which the router has to forward to this computer. How to set it up, and what players and hosts can see of each other:
docs/tag_server.md. Stop it with Ctrl+C.

delete, block and unblock also work while the server runs: it does them within some seconds, or as it next starts."""
import argparse
import configparser
import hashlib
import hmac
import json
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
        self.left, self.when = [float(burst)] * places, [0.0] * places
        self.key = secrets.token_bytes(16)

    def place(self, ip):
        return int.from_bytes(hashlib.blake2b(ip.encode(), key=self.key, digest_size=4).digest(), "little") % len(self.left)

    def any(self, ip, now):
        i = self.place(ip)
        self.left[i] = min(self.burst, self.left[i] + max(0.0, now - self.when[i]) * self.rate)
        self.when[i] = now
        return self.left[i] >= 1

    def take(self, ip, now):
        if not self.any(ip, now):
            return False
        self.left[self.place(ip)] -= 1
        return True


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
                if not re.fullmatch("[0-9a-f]{12}", who):
                    raise ValueError("player")
                card = clean_card(bytes.fromhex(p["card"]).ljust(CARD, b"\0")[:CARD]) if p["card"] else None
                met = {str(k): [str(v[0]), float(v[1])] for k, v in p["met"].items()}
                self.players[who] = Player(str(p["key"]), float(p["seen"]), card, bool(p["blocked"]), met)
        except (OSError, ValueError, KeyError, TypeError, AttributeError, IndexError) as e:
            raise BrokenFile("%s cannot be read (%s: %s). Put a copy of it back, or move it away to start with no cards."
                             % (self.path, type(e).__name__, e))

    def write(self):
        players = {who: {"key": p.key, "seen": int(p.seen), "card": p.card.hex() if p.card else "", "blocked": p.blocked,
                         "met": {k: [v[0], int(v[1])] for k, v in p.met.items()}} for who, p in self.players.items()}
        d = {"version": 1, "salt": self.salt.hex(), "secret": self.secret.hex(), "room": self.room, "players": players}
        new = self.path + ".new"
        with os.fdopen(os.open(new, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w", encoding="utf-8") as f:
            json.dump(d, f, indent=0)
            f.flush()
            os.fsync(f.fileno())
        os.replace(new, self.path)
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
        self.left, self.when = 10.0, now


class Server:
    """answer() is all there is to a packet: bytes and where they came from in, the answer or None out. No socket in here."""

    def __init__(self, book, password, players=100, days=60, new_an_hour=10, log=print, clock=time.monotonic, shared=False):
        self.shared = shared  # everybody comes from one address (a container's), so an address says nothing about who it is
        self.book, self.limit, self.days, self.log, self.clock = book, players, days, log, clock
        self.room = room_key(password, book.salt)
        self.boot = secrets.token_bytes(32)
        self.sessions = {}  # name (8 bytes) -> Session: at most one a player
        self.used = {}  # a CHALLENGE's cookie that logged in -> (until, address, the answer): once each
        self.hellos = Allowance(30, 3)
        self.all_hellos = Allowance(1000, 1000, 1)
        self.wrong = Allowance(30, 1 / 20)
        self.new = Allowance(max(1, new_an_hour), new_an_hour / 3600)
        self.counts = dict.fromkeys(("turned away", "wrong passwords", "over a limit"), 0)
        self.swept = self.clock()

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
        if not self.hellos.take("%s %d" % address if self.shared else address[0], now) or not self.all_hellos.take("", now):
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
        if len(self.used) >= USED_MAX:
            self.counts["over a limit"] += 1
            return None
        up, down = session_keys(self.room, nonce, stamp, cookie, self.book.salt)
        if not up.good(data):
            self.counts["wrong passwords" if self.wrong.take(address[0], now) else "over a limit"] += 1
            return None
        key = hashlib.sha256(up.stream(data[48:64], 0)).hexdigest()
        # After many wrong ones from an address a right password is met with the same silence, or guessing would go on; but not from
        # who has been here before: nobody can lock those out, not even from the same address.
        if not self.wrong.any(address[0], now) and self.book.name_of(key) not in self.book.players:
            self.counts["over a limit"] += 1
            return None
        status, who = self.admit(key, address, now)
        reply = down.seal(WELCOME, cookie[:8], 0, bytes([status]) + bytes(15))
        self.used[cookie] = (now + COOKIE_LASTS + 2, address, data, reply)
        if status == OK:
            for s in [s for s in self.sessions.values() if s.who == who]:
                del self.sessions[s.name]
            self.sessions[cookie[:8]] = Session(cookie[:8], address, who, up, down, now)
            self.log("player %s is here (%s:%d)" % (who, *address))
        return reply

    def admit(self, key, address, now):
        who = self.book.name_of(key)
        p = self.book.players.get(who)
        if p and p.blocked:
            self.log("player %s is blocked and was turned away (%s:%d)" % (who, *address))
            return BLOCKED, who
        if not p:
            if self.count() >= self.limit:
                self.sweep_old()
            if self.count() >= self.limit:
                self.log("the server is full: a new player was turned away (%s:%d)" % address)
                return FULL, who
            if not self.shared and not self.new.take(address[0], now):
                self.log("too many new players from one address in an hour (%s:%d)" % address)
                return FULL, who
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
        s.left, s.when = min(10.0, s.left + (now - s.when) * 2), now
        if s.left < 1:
            self.counts["over a limit"] += 1
            return None
        s.left -= 1
        counter = struct.unpack_from("<I", data, 16)[0]
        if counter == s.counter and data == s.question:
            return s.answer  # it was lost on the way
        if counter <= s.counter or not s.up.good(data):
            self.counts["turned away"] += 1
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
        now = self.clock()
        self.used = {c: u for c, u in self.used.items() if u[0] > now}
        for s in list(self.sessions.values()):
            if now - s.heard > SILENCE:
                self.end(s, "has gone quiet")
        if now - self.swept >= 60:
            self.swept = now
            self.sweep_old()
            if any(self.counts.values()):
                self.log("in the last minute: " + ", ".join("%d %s" % (n, what) for what, n in self.counts.items() if n))
                self.counts = dict.fromkeys(self.counts, 0)

    def do(self, command, who):
        """The host's delete, block and unblock."""
        p = self.book.players.get(who)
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
    with open(path + ".now", encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.fullmatch(r"(delete|block|unblock) ([0-9a-f]{12})", line.strip())
            if m:
                server.do(*m.groups())
    os.remove(path + ".now")
    return True


def run(args, files):
    password, port, players, days, new = settings(files["settings"], args)
    book = open_book(files["book"], password)
    server = Server(book, password, players, days, new, log=stamp_log, clock=lambda: time.monotonic() * args.test_speed, shared=args.shared)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.bind((args.bind, port))
    except OSError as e:
        raise Trouble("UDP port %d cannot be had (%s). Does the server run already?" % (port, e))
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
                reply = server.answer(data, address)
                if reply:
                    try:
                        sock.sendto(reply, address)
                    except OSError:
                        pass  # as if lost on the way
            now = time.monotonic()
            if now - last >= 1:
                last = now
                server.sweep()
                ordered = take_orders(server, files["orders"])
                if book.dirty and (ordered or now - book.written >= 10):  # (the host looks at the list next)
                    book.written = now
                    try:
                        book.write()
                    except OSError as e:
                        stamp_log("the cards cannot be written (%s); trying again" % e)
    except KeyboardInterrupt:
        pass
    finally:
        book.write()
        sock.close()
        stamp_log("stopped")


def show(files):
    if not os.path.exists(files["book"]):
        print("No cards yet: %s is not there." % files["book"])
        return
    book = Book(files["book"])
    print("%-12s  %-16s  %-10s  %s" % ("ID", "last here", "name", "message"))
    for who, p in sorted(book.players.items(), key=lambda i: -i[1].seen):
        name, message = ("(blocked)", "") if p.blocked else ("(no card yet)", "") if not p.card else (words(p.card, 0x10, 10), words(p.card, 0x26, 26))
        print("%-12s  %-16s  %-10s  %s" % (who, time.strftime("%Y-%m-%d %H:%M", time.localtime(p.seen)), name, message))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", nargs="?", default="run", choices=["run", "list", "delete", "block", "unblock"])
    ap.add_argument("id", nargs="?", help="a player's ID, as list shows it")
    ap.add_argument("--dir", default=os.path.dirname(os.path.abspath(__file__)), help="where the settings and the cards are (default: beside this file)")
    ap.add_argument("--port", type=int, help="the UDP port, instead of the settings file's")
    ap.add_argument("--bind", default="0.0.0.0", help="the address of this computer to listen on (default: all of them)")
    ap.add_argument("--shared", action="store_true", help="all players come from one address, as in a container: do not count by address what would hurt them all")
    ap.add_argument("--test-speed", type=float, default=1.0, help=argparse.SUPPRESS)  # tools/tagservertest.py's: its minutes are shorter
    args = ap.parse_args(argv)
    files = {k: os.path.join(args.dir, "khrevita_tag_server." + v) for k, v in (("settings", "ini"), ("book", "json"), ("orders", "todo"))}
    try:
        if args.command == "run":
            run(args, files)
        elif args.command == "list":
            show(files)
        else:
            if not re.fullmatch("[0-9a-f]{12}", args.id or ""):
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
