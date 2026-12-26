"""The Tag Mode server (server/khrevita_tag_server.py) without a network: a player in Python, a clock of the test's own, and
packets nobody should send. The game's side against the running server: tools/tagservertest.py."""
import ast
import hashlib
import importlib.util
import json
import os
import pty
import random
import signal
import socket
import struct
import subprocess
import sys
import time
from pathlib import Path

import pytest

spec = importlib.util.spec_from_file_location("tag_server", os.environ.get("KHR_TAG_SERVER") or Path(__file__).resolve().parents[2] / "server/khrevita_tag_server.py")
ts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ts)

PASSWORD = "correct horse"


def random_bytes(n, rng=random):
    """randbytes, which Python 3.8 has not."""
    return bytes(rng.randrange(256) for _ in range(n))


rooms = {}


def room_key(password, salt):
    """The server's, each once: many players come from one room."""
    k = password, salt, ts.ROUNDS
    if k not in rooms:
        rooms[k] = ts.room_key(password, salt)
    return rooms[k]


@pytest.fixture(autouse=True)
def quick(monkeypatch):
    """The password's rounds and the curve cost milliseconds each, and most tests have hundreds of logins: they get few rounds, and a sum in the curve's
    place that has only its shape (both sides come to the same). `real_curve` puts it back."""
    monkeypatch.setattr(ts, "ROUNDS", 10)
    monkeypatch.setattr(ts, "x25519", lambda secret, point: (int.from_bytes(secret, "little") * int.from_bytes(point, "little") % ts.PRIME).to_bytes(32, "little"))


real_x25519, REAL_ROUNDS = ts.x25519, ts.ROUNDS


def real_curve(monkeypatch):
    monkeypatch.setattr(ts, "x25519", real_x25519)
    monkeypatch.setattr(ts, "ROUNDS", REAL_ROUNDS)


class World:
    def __init__(self, path="", **options):
        self.t = 1000.0
        self.lines = []
        self.path = str(path)
        self.options = dict(dict(new_an_hour=1000), **options)
        self.book = ts.Book(self.path, wall=lambda: 1.8e9 + self.t)
        self.start()

    def start(self, password=PASSWORD):
        self.server = ts.Server(self.book, password, log=self.lines.append, clock=lambda: self.t, **self.options)

    def send(self, data, address):
        reply = self.server.answer(data, address)
        assert reply is None or len(reply) <= len(data)  # never more back than came
        return reply


def make_card(n, message="hi", name=None):
    c = bytearray(128)
    c[0] = n & 15
    c[0x10:0x26] = (name or "P%d" % n).encode("utf-16-le").ljust(22, b"\0")
    c[0x26:0x5C] = message.encode("utf-16-le").ljust(54, b"\0")
    c[0x65], c[0x67], c[0x68], c[0x6B] = 10, 31, 5, 9
    return bytes(c)


class Player:
    def __init__(self, world, n, password=PASSWORD, ip=None, card=None):
        self.w, self.n, self.password = world, n, password
        self.address = (ip or "10.0.%d.%d" % (n // 250, n % 250 + 1), 5000 + n)
        self.card, self.tag = card or make_card(n), bytes(8)

    def hello(self):
        self.nonce = random_bytes(16)
        return ts.head(ts.HELLO, 96) + self.nonce + bytes(72)

    def heard(self, r):
        assert len(r) == 96 and r[:8] == ts.head(ts.CHALLENGE, 96) and r[8:24] == self.nonce
        self.stamp, self.cookie, self.salt, self.server = r[24:28], r[32:48], r[48:64], r[64:]

    def knock(self):
        r = self.w.send(self.hello(), self.address)
        if r:
            self.heard(r)
        return r

    def secret(self):
        return hashlib.sha256(b"secret %d" % self.n).digest()

    def login_packet(self):
        room, self.passing = room_key(self.password, self.salt), random_bytes(32)
        p = ts.head(ts.LOGIN, 144) + self.nonce + self.stamp + bytes(4) + self.cookie + ts.public(self.passing)
        first = ts.first_key(room, p, self.salt, self.server, ts.x25519(self.passing, self.server))
        p += ts.Keys(first, b"c").stream(ts.public(self.secret()), 0)
        self.second = ts.second_key(first, p, ts.x25519(self.secret(), self.server))
        p += ts.Keys(self.second, b"c").sign(p)
        self.asked = p + ts.gate(room, p)
        return self.asked

    def welcomed(self, r):
        """The status; from here on there are the session's keys."""
        assert len(r) == 88 and r[:24] == ts.head(ts.WELCOME, 88) + self.cookie[:8] + bytes(8)
        self.counter = 0
        self.up, self.down = ts.session_keys(self.second, self.asked, r[24:56], ts.x25519(self.passing, r[24:56]), ts.x25519(self.secret(), r[24:56]))
        assert self.down.good(r)
        plain = self.down.stream(r[56:72], 0)
        assert plain[1:] == bytes(15)
        return plain[0]

    def login(self):
        assert self.knock()
        r = self.w.send(self.login_packet(), self.address)
        return None if r is None else self.welcomed(r)

    def open(self, r, kind):
        assert r[:8] == ts.head(kind, len(r)) and r[8:16] == self.cookie[:8]
        assert struct.unpack("<II", r[16:24]) == (self.counter, 0) and self.down.good(r)
        return self.down.stream(r[24:-16], self.counter)

    def packet(self, kind, plain):
        self.counter += 1
        return self.up.seal(kind, self.cookie[:8], self.counter, plain)

    def post(self, want=1):
        """The status and the card handed over (None: none)."""
        r = self.w.send(self.packet(ts.POST, self.tag + bytes([want]) + bytes(7) + self.card), self.address)
        if r is None:
            return None
        plain = self.open(r, ts.MAIL)
        assert len(plain) == 144
        if not plain[1]:
            assert plain[8:] == bytes(136)
            return plain[0], None
        self.offered = plain[8:16]
        return plain[0], plain[16:]

    def meet(self):
        """Posts, and has the card it gets."""
        status, card = self.post()
        if card:
            self.tag = self.offered
            assert self.post(0) == (ts.OK, None)
        return card

    def who(self):
        return self.w.book.name_of(ts.public(self.secret()).hex())


def name(card):
    return card[0x10:0x26].decode("utf-16-le").rstrip("\0")


def note(card):
    return card and card[0x26:0x5C].decode("utf-16-le").rstrip("\0")


def test_a_card_waits_for_who_comes_later():
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    assert a.login() == ts.OK and a.meet() is None
    w.send(a.packet(ts.BYE, bytes(16)), a.address)
    assert not w.server.sessions
    w.t += 5 * 86400
    assert b.login() == ts.OK
    card = b.meet()
    assert name(card) == "P1" and card[0x5E:0x64].hex() == a.who() and card[:0x5E] == a.card[:0x5E]
    assert a.login() == ts.OK and name(a.meet()) == "P2"


def test_both_there_meet_within_two_questions():
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), b.login()
    assert a.meet() is None
    assert name(b.meet()) == "P1" and name(a.meet()) == "P2"


def test_offered_until_had_then_not_again_for_days():
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), a.post(), b.login()
    for _ in range(3):  # the game has not had it yet
        assert name(b.post()[1]) == "P1"
        w.t += 1
    assert name(b.meet()) == "P1"
    for _ in range(4):
        w.t += 15 * 3600
        b.login()  # (with the tag of the last visit, as after a lost line)
        assert b.post() == (ts.OK, None)
    w.t += 13 * 3600
    b.tag = bytes(8)
    b.login()
    assert name(b.meet()) == "P1"


def test_a_changed_look_comes_next_day():
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), a.post(), b.login(), b.meet()
    a.card = make_card(3)
    a.post()
    w.t += 3600
    b.login()
    assert b.post() == (ts.OK, None)
    w.t += 20 * 3600
    b.login()
    assert name(b.meet()) == "P3"


def test_a_changed_note_comes_next_day():
    """Once, to those who had the card; the day is the server's clock."""
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), a.post(), b.login(), b.meet()
    a.card = make_card(1, "new")
    a.post()
    w.t += ts.CHANGED_AFTER - 10
    b.login()
    assert b.post() == (ts.OK, None)
    w.t += 10
    b.login()
    assert note(b.meet()) == "new"
    a.login()
    for hours in range(0, 72, 6):  # the same one: only by the rule for lost letters
        b.login()
        assert b.post() == (ts.OK, None), hours
        w.t += 6 * 3600
    b.tag = bytes(8)
    b.login()
    assert note(b.meet()) == "new"


def test_a_note_taken_away_or_put_back_is_no_new_one():
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), a.post(), b.login(), b.meet()
    for message in ("", "hi"):
        a.card = make_card(1, message)
        a.login(), a.post()
        w.t += 25 * 3600
        b.login()
        assert b.post() == (ts.OK, None)
    a.card = make_card(1, "bye")
    a.login(), a.post()
    assert note(b.meet()) == "bye"


def test_a_note_changed_while_the_card_is_on_its_way():
    """The game has the first one; the second is another day's."""
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), a.post(), b.login()
    assert note(b.post()[1]) == "hi"
    b.tag = b.offered
    a.card = make_card(1, "second")
    a.post()
    assert b.post() == (ts.OK, None)
    w.t += 25 * 3600
    b.login()
    assert note(b.meet()) == "second"


def test_a_new_note_is_not_in_the_way_of_others():
    """A game before 1.3.2 refuses the letter it has, and says that it had the card: that is the end of it, and the next card comes."""
    w = World()
    a, b, old = Player(w, 1), Player(w, 2), Player(w, 3)
    a.login(), a.post(), old.login(), old.meet()
    a.card = make_card(1, "new")
    a.post()
    w.t += 25 * 3600
    b.login(), b.post(0), old.login()
    got = []
    for _ in range(100):
        card = old.meet()
        if card:
            got.append(name(card))
        w.t += 5
    assert sorted(got) == ["P1", "P2"]


def test_a_new_note_of_one_who_looks_like_another():
    """Two of one name and look: another's note is not taken for a new one of the first."""
    w = World()
    a, b, c = Player(w, 1), Player(w, 2, card=make_card(1, "another's")), Player(w, 3)
    a.login(), a.post(), c.login(), c.meet()
    b.login(), b.post()
    w.t += 25 * 3600
    c.login()
    assert c.post() == (ts.OK, None)
    a.login(), a.post()
    a.card = make_card(1, "new")
    a.post()
    assert note(c.meet()) == "new"


def test_a_file_of_an_older_server(tmp_path):
    """It says nothing of notes: the one there now counts as the one they had."""
    path = tmp_path / "book.json"
    w = World(path)
    a, b = Player(w, 1), Player(w, 2)
    a.login(), a.post(), b.login(), b.meet()
    w.book.write()
    d = json.loads(path.read_text())
    for p in d["players"].values():
        assert all(len(m) == 3 for m in p["met"].values())
        p["met"] = {k: m[:2] for k, m in p["met"].items()}
    path.write_text(json.dumps(d))
    again = World(path)
    again.t = w.t + 25 * 3600
    a.w = b.w = again
    b.login()
    assert b.post() == (ts.OK, None)
    a.card = make_card(1, "new")
    a.login(), a.post()
    assert note(b.meet()) == "new"


def test_one_a_minute_and_the_present_first():
    w = World()
    for n in range(1, 6):
        p = Player(w, n)
        p.login(), p.post()
        w.send(p.packet(ts.BYE, bytes(16)), p.address)
        w.t += 100
    here = Player(w, 1)
    here.login(), here.post(0)
    b = Player(w, 9)
    b.login()
    got = []
    for _ in range(100):
        card = b.meet()
        if card:
            got.append((w.t, name(card)))
        w.t += 5
    assert [g[1] for g in got] == ["P1", "P5", "P4", "P3", "P2"]
    assert all(y[0] - x[0] >= 60 for x, y in zip(got, got[1:]))


def test_same_look_is_not_handed_out():
    """Two consoles of one player, or two who changed nothing: the game would refuse the second letter."""
    w = World()
    a, b, c = Player(w, 1), Player(w, 2, card=make_card(1)), Player(w, 3)
    a.login(), a.post(), b.login()
    assert b.post() == (ts.OK, None)
    c.login()
    assert name(c.meet()) == "P1"
    w.t += 100
    assert c.post() == (ts.OK, None)


def test_wrong_password_is_answered_with_nothing_and_counted():
    w = World()
    p = Player(w, 1, password="wrong horse")
    assert all(p.login() is None for _ in range(19))
    assert not w.server.sessions and not w.book.players and w.server.counts["wrong passwords"] == 19
    w.t += 61
    w.server.sweep()
    assert w.lines == ["in the last minute: 19 wrong passwords"]


def guess(w, ip, times, n=900):
    """A stranger at an address of their own, with wrong passwords; the seconds between them are the test's."""
    p = Player(w, n, password="wrong horse", ip=ip)
    for i in range(times):
        if i % 20 == 0:
            p.address = (ip, random.randrange(1024, 65536))  # (one port is asked for a while only)
        assert p.login() is None
    return p


def test_twenty_wrong_passwords_block_an_address_longer_each_time():
    w = World()
    lengths = []
    for _ in range(5):
        guess(w, "10.5.5.5", 20)
        w.server.counts = dict.fromkeys(w.server.counts, 0)
        guess(w, "10.5.5.5", 25)  # (nor do these make it longer)
        assert w.server.counts["wrong passwords"] == 0
        lengths.append(w.server.guessers.left("10.5.5.5", w.t))
        new = Player(w, 1, ip="10.5.5.5")
        w.t += lengths[-1] - 1
        assert new.login() is None
        w.t += 1
    assert lengths == [3600, 4 * 3600, 16 * 3600, 86400, 86400]
    assert new.login() == ts.OK
    assert sum("is blocked for" in x for x in w.lines) == 5 and "10.5.5.5 is blocked for 1 hour: too many wrong passwords" in w.lines
    w.t += 8 * 86400  # long ago: a short one again
    guess(w, "10.5.5.5", 20)
    assert w.server.guessers.left("10.5.5.5", w.t) == 3600


def test_a_slow_typist_is_not_blocked():
    """khr_post.c with a password mistyped: one LOGIN, said six times in 12 s, then again after 60 s, 60, 60, 80, 160, 320. Two consoles
    in one house, and somebody who opens Tag Mode anew every minute."""
    w = World()
    ps = [Player(w, n, password="wrong horse", ip="10.0.0.8") for n in range(2)]
    for p, waits in ((ps[0], [60, 60, 60, 80, 160, 320] * 3), (ps[1], [48] * 40)):
        for wait in waits:
            p.knock()
            packet = p.login_packet()
            for pause in (1, 1, 2, 2, 3, 3):
                assert w.send(packet, p.address) is None
                w.t += pause
            w.t += wait
    assert not w.server.guessers.left("10.0.0.8", w.t) and Player(w, 5, ip="10.0.0.8").login() == ts.OK


def test_forged_addresses_block_nobody():
    """Whoever writes a friend's address on a packet does not see the answer, so has no cookie."""
    w = World()
    friend = Player(w, 1, ip="10.0.0.9")
    for n in range(3000):
        address = ("10.0.0.9", n + 1)
        w.send(ts.head(ts.HELLO, 96) + random_bytes(16) + bytes(72), address)
        w.send(ts.head(ts.LOGIN, 144) + random_bytes(16) + struct.pack("<II", int(w.t), 0) + random_bytes(112), address)
        # a cookie of one's own does not fit another address
        if n % 100 == 0:
            p = Player(w, 77, password="wrong horse", ip="10.6.6.6")
            p.knock()
            w.send(p.login_packet(), address)
            w.t += 1
    assert not w.server.guessers.who and not w.server.held.who and not w.lines
    w.t += 1
    assert friend.login() == ts.OK


def test_one_cookie_is_not_a_licence_to_guess():
    w = World()
    p = Player(w, 1, password="wrong horse")
    p.knock()
    for n in range(500):
        p.password = "wrong %d" % n
        w.send(p.login_packet(), p.address)
    assert w.server.counts["wrong passwords"] == 6 and w.server.counts["over a limit"] == 494


def test_wrong_passwords_lock_out_nobody_who_was_here():
    w = World()
    friend, new = Player(w, 1, ip="10.0.0.1"), Player(w, 2, ip="10.0.0.1")
    assert friend.login() == ts.OK
    guess(w, "10.0.0.1", 150)
    w.t += 1
    assert w.server.guessers.left("10.0.0.1", w.t) and friend.login() == ts.OK and friend.post()[0] == ts.OK
    before = dict(w.server.counts)
    assert new.login() is None  # as a wrong one: a guesser cannot tell
    assert {k for k, v in w.server.counts.items() if v != before[k]} == {"from blocked addresses"}
    assert new.who() not in w.book.players and not w.server.used.get(new.cookie)
    w.server.do("unblock", "10.0.0.1")
    assert new.login() == ts.OK


def test_one_address_for_all_is_never_blocked():
    w = World(shared=True)
    friend, new = Player(w, 1, ip="172.17.0.1"), Player(w, 2, ip="172.17.0.1")
    assert friend.login() == ts.OK
    for n in range(400):
        guess(w, "172.17.0.1", 1, n=100 + n)
        w.t += 0.5
    assert not w.server.guessers.who and friend.login() == ts.OK
    assert new.login() is None and sum("very many wrong passwords" in x for x in w.lines) == 1
    w.t += 600
    w.server.sweep()
    assert new.login() == ts.OK and sum("have stopped" in x for x in w.lines) == 1


def test_a_patient_guesser_meets_the_days_limit():
    """19 in ten minutes, just below the block, for a whole day. And a game with a mistyped password, left alone for five hours."""
    w = World()
    seen = 0
    for _ in range(144):
        before = w.server.counts["wrong passwords"]
        guess(w, "10.5.5.5", 19)
        seen += w.server.counts["wrong passwords"] - before
        w.t += 601
    assert seen <= 400 and any("10.5.5.5 is blocked" in x for x in w.lines)
    for _ in range(5 * 3600 // 320):
        guess(w, "10.5.5.6", 1)
        w.t += 320
    assert not w.server.guessers.left("10.5.5.6", w.t)


def test_a_friends_address_on_forged_packets():
    """Thousands of HELLOs a second with a friend's address on them, from ports at random: the friend's own still gets an answer within the
    game's six tries. (From an address nobody has played from there is less room.)"""
    w = World()
    friend = Player(w, 1, ip="10.0.0.9")
    assert friend.login() == ts.OK
    rng = random.Random(3)
    for rate in (1000, 4000):
        answered = []
        for _ in range(6):
            for _ in range(rate):
                w.send(ts.head(ts.HELLO, 96) + bytes(88), ("10.0.0.9", rng.randrange(1024, 65536)))
                w.t += 1 / rate
            answered.append(friend.knock() is not None)
        assert sum(answered) >= 5, (rate, answered)
    assert sum(w.send(ts.head(ts.HELLO, 96) + bytes(88), ("10.0.0.10", n + 1)) is not None for n in range(3000)) <= 200


def test_new_players_all_together_from_one_address():
    """In a container one member with the password took every place in a tenth of a second."""
    w = World(shared=True, new_an_hour=10)
    said = []
    for n in range(130):
        said.append(Player(w, n, ip="172.17.0.1").login())
        w.t += 0.05
    assert said == [ts.OK] * 20 + [ts.FULL] * 110 and Player(w, 3, ip="172.17.0.1").login() == ts.OK
    w.t += 1800
    assert Player(w, 500, ip="172.17.0.1").login() == ts.OK


def test_one_guesser_cannot_use_up_what_all_may_guess():
    w = World()
    for _ in range(100):
        guess(w, "10.5.5.5", 20)
        w.t += 5
    assert w.server.all_wrong.left > 250 and Player(w, 1).login() == ts.OK
    for n in range(40):  # many can, and then those who were here still get in
        guess(w, "10.4.4.%d" % n, 19)
    w.t += 1
    assert Player(w, 2).login() is None and Player(w, 1).login() == ts.OK
    assert not [ip for ip in w.server.guessers.who if ip.startswith("10.4") and w.server.guessers.left(ip, w.t)]


def test_the_tables_stay_small():
    w = World()
    watch = w.server.guessers
    for n in range(200):
        for _ in range(20):
            watch.strike("10.1.0.%d" % n, w.t)
    for n in range(30000):  # does not push out those who are blocked
        watch.strike("11.%d.%d.%d" % (n >> 16, n >> 8 & 255, n & 255), w.t + n / 1000)
    assert len(watch.who) <= ts.WATCHED_MAX and all(watch.left("10.1.0.%d" % n, w.t) for n in range(200))
    for n in range(9000):
        for _ in range(20):
            watch.strike("12.0.%d.%d" % (n >> 8, n & 255), w.t + n)
    assert len(watch.who) <= ts.WATCHED_MAX
    for n in range(3000):
        p = Player(w, n, password="wrong", ip="13.0.%d.%d" % (n >> 8, n & 255))
        p.login()
    s = w.server
    assert len(s.wrong_before) <= 1024 and len(s.homes) <= 1024 and not s.used and not s.sessions


def test_blocks_are_kept_over_a_restart(tmp_path):
    path = str(tmp_path / "blocks.json")
    w = World(blocks=ts.Blocks(path))
    p = Player(w, 1)
    p.login()
    guess(w, "10.5.5.5", 20)
    for _ in range(130):
        w.server.misbehaved(p.who(), 1, "a test", w.t)
    w.server.write_blocks()
    assert (tmp_path / "blocks.json").stat().st_mode & 0o077 == 0
    who = p.who()

    def after(wall):
        """The seconds the two have still to wait, by what the computer's clock says at the next start."""
        book = ts.Book("", wall=lambda: wall)
        s = ts.Server(book, PASSWORD, clock=lambda: 7.0, blocks=ts.Blocks(path), log=w.lines.append)
        return round(s.guessers.left("10.5.5.5", 7)), round(s.held.left(who, 7))
    now = w.book.wall()
    assert after(now) == (3600, 600) and after(now + 1000) == (2600, 0)
    assert after(0) == (3600, 600) and after(now - 5000) == (3600, 600)  # a clock that went back blocks nobody for ever
    assert after(now + 1e9) == (0, 0)
    w.server.do("unblock", "10.5.5.5"), w.server.do("unblock", who), w.server.do("unblock", "10.5.5.5")
    w.server.write_blocks()
    assert after(now) == (0, 0) and "it is not blocked" in w.lines[-1]


def test_a_damaged_list_of_blocks_stops_nothing(tmp_path):
    path = tmp_path / "blocks.json"
    good = {"version": 1, "addresses": {"10.5.5.5": [2000000000, 1]}, "players": {}}
    bad = ["", "{", "[]", "{}", "[" * 100000, "\0" * 50, "x" * (1 << 21), json.dumps(dict(good, version=2)), json.dumps(dict(good, players=[])),
           json.dumps(dict(good, addresses={"\x1b[2J": [1, 1]})), json.dumps(dict(good, addresses={"10.5.5.5": 5})), json.dumps(dict(good, addresses={"10.5.5.5": [1e400, 1]})),
           json.dumps(dict(good, addresses={"10.5.5.5": [1, 0]})), json.dumps(dict(good, addresses={"10.5.5.5": [10 ** 400, 1]})), json.dumps(dict(good, addresses={"10.5.5.5": [True, "1"]}))]
    for text in bad:
        path.write_text(text)
        lines = []
        b = ts.open_blocks(str(path), lines.append)
        assert not b.addresses and not b.players and len(lines) == 1 and not path.exists() and (tmp_path / "blocks.json.damaged").read_text() == text
        assert World(blocks=b).server
    path.write_text(json.dumps(good))
    assert ts.open_blocks(str(path), bad.append).addresses == {"10.5.5.5": (2000000000, 1)}
    path.write_text(json.dumps(dict(good, addresses={"10.%d.%d.1" % (n >> 8, n & 255): [2000000000, 9] for n in range(20000)})))
    assert len(World(blocks=ts.Blocks(str(path))).server.guessers.who) == ts.WATCHED_MAX


def test_the_computers_clock_is_set():
    """A Raspberry Pi has no clock of its own: it starts years ago and hears the time from the network."""
    w = World(days=60)
    a, b = Player(w, 1), Player(w, 2)
    a.login(), a.post(), b.login(), b.meet()
    guess(w, "10.5.5.5", 20)
    for by in (56 * 365 * 86400, -80 * 365 * 86400, 24 * 365 * 86400):
        old = w.book.wall
        w.book.wall = lambda old=old, by=by: old() + by
        for _ in range(100):
            w.t += 1
            w.server.sweep()
        assert len(w.book.players) == 2 and all(p.seen <= w.book.wall() for p in w.book.players.values())
        assert 3000 < w.server.guessers.left("10.5.5.5", w.t) <= 3600
    w.t += 4 * 86400
    b.tag = bytes(8)
    b.login()
    assert name(b.meet()) == "P1"  # (nothing they had lies in the future)
    w.t += 61 * 86400
    w.server.swept = 0
    w.server.sweep()
    assert not w.book.players  # days that did pass count


# --- players with the password ---


def play(w, p, seconds, line=lambda: True, repeats=1, speed=1):
    """khr_post.c's pattern: a question every five seconds, the same bytes again after 1, 1, 2, 2, 3, 3 s, then a new login ten seconds later; a card taken is told
    at once. `line` says whether a packet gets through, either way; `repeats`: how often the network brings it."""
    end = w.t + seconds
    while w.t < end:
        def ask(packet):
            for pause in (1, 1, 2, 2, 3, 3):
                got = None
                for _ in range(repeats):
                    if line():
                        got = w.send(packet, p.address) or got
                if got and line():
                    return got
                w.t += pause / speed
            return None
        p.nonce = random_bytes(16)
        r = ask(ts.head(ts.HELLO, 96) + p.nonce + bytes(72))
        if r:
            p.heard(r)
            r = ask(p.login_packet())
            assert r is None or p.welcomed(r) == ts.OK
        while r and w.t < end:
            r = ask(p.packet(ts.POST, p.tag + b"\1" + bytes(7) + p.card))
            if r:
                plain = p.open(r, ts.MAIL)
                assert plain[0] == ts.OK
                if plain[1]:
                    p.tag = plain[8:16]
                    continue
                w.t += 5 / speed
        w.t += 10 / speed


def test_a_game_is_never_held_off():
    rng = random.Random(1)
    for loss, repeats, speed in ((0, 1, 1), (0.5, 1, 1), (0.7, 3, 2), (0, 6, 2)):
        w = World()
        others = [Player(w, n) for n in range(10, 20)]
        for o in others:
            o.login(), o.post()
        for n in range(3):
            play(w, Player(w, n), 3600, lambda: rng.random() >= loss, repeats, speed)
        assert not any(w.server.held.left(who, w.t) or e[2] for who, e in w.server.held.who.items()), (loss, repeats, speed)


def test_who_comes_and_goes_all_the_time_is_never_held_off():
    w = World()
    p, twin = Player(w, 1), Player(w, 1, ip="10.0.9.9")  # (the same settings on a second console: each login ends the other's session)
    for _ in range(300):  # a new start of Tag Mode takes five seconds for the password alone
        for q in (p, twin):
            assert q.login() == ts.OK and q.post()[0] == ts.OK
        w.send(p.packet(ts.BYE, bytes(16)), p.address)
        w.t += 11


def test_who_comes_in_over_and_over_is_held_off():
    w = World()
    p, friend = Player(w, 1), Player(w, 2, ip="10.0.0.2")
    lengths = []
    for _ in range(3):
        n = 0
        while p.login() == ts.OK:
            n, w.t = n + 1, w.t + 1
        assert n == 119 and p.post() is None and p.login() == ts.FULL
        lengths.append(w.server.held.left(p.who(), w.t))
        assert friend.login() == ts.OK  # nobody else
        p.login(), w.server.do("delete", p.who())  # nor does another beginning help
        assert p.login() == ts.FULL
        w.t += lengths[-1] + 1
    assert [round(x, -2) for x in lengths] == [600, 2400, 9600] and p.login() == ts.OK
    assert sum("is held off for" in x for x in w.lines) == 3


def test_a_flood_from_a_member():
    w = World()
    p = Player(w, 1)
    p.login()
    answered = 0
    for _ in range(140):
        answered += p.post(0) is not None
        w.t += 0.001
    assert answered == 10 and not w.server.sessions and p.login() == ts.FULL
    assert "a flood of questions" in w.lines[-1]


def test_somebody_on_the_way_cannot_have_a_player_held_off():
    """Who sees the packets pass can say old ones again and make up others in the player's name, but none that are proven."""
    w = World()
    p = Player(w, 1)
    p.login(), p.post()
    old = p.packet(ts.POST, bytes(16) + p.card)
    w.send(old, p.address)
    p.post()
    for n in range(2000):
        w.send(old, p.address)
        w.send(old[:16] + struct.pack("<I", 1000 + n) + old[20:], p.address)
    assert p.post()[0] == ts.OK and not w.server.held.left(p.who(), w.t)


def test_cards_that_are_none_hold_off():
    w = World()
    p = Player(w, 1, card=make_card(1)[:0x65] + b"\xff" + make_card(1)[0x66:])
    p.login()
    said = []
    while said[-1:] != [None]:
        r = p.post()
        said.append(r and r[0])
        w.t += 5
    assert said == [ts.BAD_CARD] * 19 + [ts.FULL, None] and p.login() == ts.FULL


def test_what_a_player_met_stays_short(monkeypatch):
    monkeypatch.setattr(ts, "MET_MAX", 3)
    w = World()
    ps = [Player(w, n) for n in range(8)]
    for p in ps:
        p.login(), p.post()
    for _ in range(5):
        assert ps[0].meet()
        w.t += 50
        ps[0].post()
        w.t += 11
    met = w.book.players[ps[0].who()].met
    assert len(met) == 3 and min(m[1] for m in met.values()) > w.book.wall() - 200


def test_the_log_stays_short():
    w = World()
    p = Player(w, 1)
    for n in range(1000):
        w.server.log("line %d" % n)
    assert len(w.lines) == 150
    guess(w, "10.5.5.5", 20)
    assert "is blocked" in w.lines[-1]  # there is room left for what matters
    w.t += 61
    w.server.sweep()
    assert "850 lines left out here" in w.lines[-1] and p


# --- the settings and the files ---


def test_passwords_easy_to_guess():
    for bad in ("password", "12345678", "1234567890123", "qwertyuiop12", "aaaaaaaaaaaa", "Passw0rd2026!", "kingdomhearts", "KingdomHearts3", "sora-riku-kairi", "abcdefghijkl", "tr0ub4d", "khrevita2026", "liverpool1", "butterfly1", "christopher", "purplecow12", "elizabeth1!", "2024Zanzibar", "dragon-tiger7", "kingdomhearts123"):
        assert ts.weakness(bad), bad
    for good in [ts.make_password() for _ in range(5000)] + ["correct horse", "purple-otter-canoe", "Vz8!kqPw2x", "zwölf Boxkämpfer"]:
        assert ts.weakness(good) is None, good


def test_warnings_as_it_starts(tmp_path):
    assert list(ts.warnings("correct horse", str(tmp_path), windows=False, root=False)) == []
    said = " ".join(ts.warnings("hunter22", str(tmp_path), windows=False, root=True))
    assert "EASY TO GUESS" in said and "root" in said and "hunter22" not in said
    tmp_path.chmod(0o777)
    assert "everybody" in list(ts.warnings("correct horse", str(tmp_path), windows=False, root=False))[0]
    assert "own user folder" in list(ts.warnings("correct horse", "/games", windows=True, home="/users/a", root=False))[0]
    assert not list(ts.warnings("correct horse", "/users/a/tag", windows=True, home="/users/a", root=False))


def test_files_are_made_private(tmp_path):
    f = tmp_path / "s.ini"
    assert ts.exposed(str(f)) is None
    f.write_text("x")
    f.chmod(0o644)
    assert "now only you can" in ts.exposed(str(f)) and f.stat().st_mode & 0o777 == 0o600 and ts.exposed(str(f)) is None
    target = tmp_path / "other"  # a trap laid where the new file goes
    target.write_text("keep")
    (tmp_path / "s.ini.new").symlink_to(target)
    ts.write_whole(str(f), {})
    assert target.read_text() == "keep" and f.read_text() == "{}" and not f.is_symlink()


def test_the_list_of_blocks_and_the_order(tmp_path, capsys):
    at = ["--dir", str(tmp_path)]
    assert ts.main(at + ["blocks"]) == 0 and "Nobody" in capsys.readouterr().out
    w = World(tmp_path / "khrevita_tag_server.json", blocks=ts.Blocks(str(tmp_path / "khrevita_tag_server.blocks.json"), wall=lambda: 0))
    w.book.wall = ts.time.time
    p, held = Player(w, 1), Player(w, 2)
    p.login(), held.login()
    w.server.do("block", p.who())
    guess(w, "10.5.5.5", 20)
    for _ in range(130):
        w.server.misbehaved(held.who(), 1, "a test", w.t)
    w.book.write(), w.server.write_blocks()
    assert ts.main(at + ["blocks"]) == 0
    out = capsys.readouterr().out
    assert "10.5.5.5" in out and p.who() in out and held.who() in out and len(out.splitlines()) == 4 and "until" in out
    assert ts.main(at + ["unblock", "10.5.5.5"]) == 0 and ts.main(at + ["block", "10.5.5.5"]) == 1 and ts.main(at + ["unblock", "10.5.5.999"]) == 1
    assert ts.take_orders(w.server, str(tmp_path / "khrevita_tag_server.todo")) and not w.server.guessers.left("10.5.5.5", w.t)
    assert ts.main(at + ["password"]) == 0 and len(capsys.readouterr().out.splitlines()[-1]) == 14


def test_all_from_one_address():
    w = World(new_an_hour=20, shared=True)
    friends = [Player(w, n, ip="172.17.0.1") for n in range(40)]
    assert all(p.login() == ts.OK for p in friends)  # at the same moment
    assert sum(friends[0].knock() is not None for _ in range(200)) <= 35
    assert friends[1].knock()  # one who floods takes nothing from the others


def test_login_needs_a_fresh_cookie_of_this_address():
    w = World()
    p = Player(w, 1)
    p.knock()
    packet = p.login_packet()
    assert w.send(packet, ("10.9.9.9", 5001)) is None
    assert w.send(packet, (p.address[0], 1)) is None
    w.t += 30
    assert w.send(packet, p.address) is None
    p.knock()
    packet = p.login_packet()
    assert w.send(packet, p.address) == w.send(packet, p.address)  # an answer that was lost is said again
    assert p.welcomed(w.send(packet, p.address)) == ts.OK
    assert p.post()[0] == ts.OK
    assert w.send(packet, p.address) is None  # but not once the session goes on
    first = next(iter(w.server.sessions.values()))
    w.send(p.packet(ts.BYE, bytes(16)), p.address)
    assert w.send(packet, p.address) in (None, w.server.used[p.cookie][3]) and not w.server.sessions and first.counter == 2
    w.start()  # another start of the server: other cookies
    assert w.send(packet, p.address) is None


# --- the keys ---


def test_the_curve_on_the_published_examples():
    """RFC 7748, sections 5.2 and 6.1."""
    x = bytes.fromhex
    for k, u, out in (("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c",
                       "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"),
                      ("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493",
                       "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957")):
        assert real_x25519(x(k), x(u)).hex() == out
    k = u = b"\x09" + bytes(31)
    for n in range(1000):
        k, u = real_x25519(k, u), k
        if n == 0:
            assert k.hex() == "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079"
    assert k.hex() == "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51"
    a, b = x("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a"), x("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb")
    nine = b"\x09" + bytes(31)
    assert real_x25519(a, nine).hex() == "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"
    assert real_x25519(b, nine).hex() == "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"
    assert real_x25519(a, real_x25519(b, nine)) == real_x25519(b, real_x25519(a, nine)) == x("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742")
    for low in (bytes(32), b"\x01" + bytes(31), (ts.PRIME - 1).to_bytes(32, "little"), ts.PRIME.to_bytes(32, "little"), (ts.PRIME + 1).to_bytes(32, "little")):
        assert real_x25519(a, low) == bytes(32)


def test_a_member_who_listens_learns_nothing(monkeypatch):
    """Whoever has the password and a recording of a whole visit: not the player's key, not the card, not a way in under that name; and the
    server's and the player's lasting keys, stolen later, do not open it either."""
    real_curve(monkeypatch)
    w = World()
    heard = []
    send = w.send

    def tapped(data, address):
        r = send(data, address)
        heard.append((data, r))
        return r
    w.send = tapped
    v = Player(w, 1, card=make_card(1, "private", "Kairi"))
    assert v.login() == ts.OK and v.post()[0] == ts.OK
    (_, challenge), (login, answer), (post, _) = heard
    salt, server, room = challenge[48:64], challenge[64:], room_key(PASSWORD, challenge[48:64])
    assert ts.gate(room, login) == login[128:]  # (this much is seen: that the password was right)
    public = ts.public(v.secret())
    assert public not in login + answer + post and v.card[:0x30] not in post
    # all that can be tried with the password and what went over the line in the place of what did not
    for known in (bytes(32), room, server, login[48:80], answer[24:56], public):
        first = ts.first_key(room, login, salt, server, known)
        assert ts.Keys(first, b"c").stream(login[80:112], 0) != public
        up, down = ts.session_keys(ts.second_key(first, login, known), login, answer[24:56], known, known)
        assert not up.good(post) and not down.good(answer)
    # the lasting keys of both, later: the login opens, the session does not
    first = ts.first_key(room, login, salt, server, ts.x25519(w.server.key, login[48:80]))
    assert ts.Keys(first, b"c").stream(login[80:112], 0) == public
    second = ts.second_key(first, login, ts.x25519(w.server.key, public))
    for passing in (bytes(32), ts.x25519(w.server.key, answer[24:56]), ts.x25519(v.secret(), login[48:80])):
        up, down = ts.session_keys(second, login, answer[24:56], passing, ts.x25519(v.secret(), answer[24:56]))
        assert not up.good(post) and not down.good(answer)


def test_nobody_comes_in_under_a_name_that_is_not_theirs(monkeypatch):
    """With the password and the public key of another player, but not their secret; and with keys that are no keys."""
    real_curve(monkeypatch)
    w = World()
    v = Player(w, 1)
    v.login()
    a = Player(w, 2)
    a.knock()
    room = room_key(PASSWORD, a.salt)

    def forged(passing, passing_public, claimed, last):
        p = ts.head(ts.LOGIN, 144) + a.nonce + a.stamp + bytes(4) + a.cookie + passing_public
        first = ts.first_key(room, p, a.salt, a.server, ts.x25519(passing, a.server) if passing else bytes(32))
        p += ts.Keys(first, b"c").stream(claimed, 0)
        p += ts.Keys(ts.second_key(first, p, last), b"c").sign(p)
        return p + ts.gate(room, p)
    e = random_bytes(32)
    for p in (forged(e, ts.public(e), ts.public(v.secret()), ts.x25519(a.secret(), a.server)), forged(e, ts.public(e), ts.public(v.secret()), ts.x25519(e, a.server)),
              forged(None, bytes(32), ts.public(v.secret()), bytes(32)), forged(e, ts.public(e), bytes(32), bytes(32)), forged(None, b"\x01" + bytes(31), bytes(32), bytes(32))):
        assert w.send(p, a.address) is None
    assert list(w.book.players) == [v.who()] and v.post()[0] == ts.OK
    assert a.login() == ts.OK and len(w.book.players) == 2


def test_a_login_changed_anywhere_is_refused(monkeypatch):
    w = World()
    p = Player(w, 1)
    p.login()
    for i in range(144):
        w.t += 1
        p.knock()
        packet = bytearray(p.login_packet())
        packet[i] ^= 1
        assert w.send(bytes(packet), p.address) is None, i
        if 80 <= i < 128:  # somebody who has the password and makes its proof fit
            packet[128:] = ts.gate(room_key(PASSWORD, p.salt), bytes(packet))
            assert w.send(bytes(packet), p.address) is None, i
        w.server.do("unblock", p.address[0])
    p.knock()
    r = bytearray(w.send(p.login_packet(), p.address))
    for i in range(24, 88):
        r[i] ^= 1
        with pytest.raises(AssertionError):
            p.welcomed(bytes(r))
        r[i] ^= 1
    assert p.welcomed(bytes(r)) == ts.OK


def test_time_does_not_tell_a_right_password_while_blocked(monkeypatch):
    """From a blocked address the server's work goes by the number of LOGINs and the clock alone, not by which of them was right; and there is little of it."""
    real = ts.x25519

    def works(passwords):
        w = World()
        Player(w, 1, ip="10.0.0.2").login()
        guess(w, "10.0.0.1", 20)
        w.t += 100
        work = []
        for i, password in enumerate(passwords):
            p = Player(w, 5 + i % 3, password=password, ip="10.0.0.1")
            p.address = ("10.0.0.1", 7000 + i)
            assert p.knock()
            packet = p.login_packet()
            n = []
            monkeypatch.setattr(ts, "x25519", lambda *a: n.append(1) or real(*a))
            for _ in range(3):
                assert w.send(packet, p.address) is None
            monkeypatch.setattr(ts, "x25519", real)
            work.append(len(n))
            w.t += 0.01
        return work
    wrong, right, mixed = works(["wrong horse"] * 100), works([PASSWORD] * 100), works([PASSWORD, "wrong horse", "wrong horse"] * 33 + ["wrong horse"])
    assert wrong == right == mixed and 20 <= sum(wrong) <= 41 and max(wrong) <= 3


def test_guessers_at_a_friends_address_are_not_in_the_friends_way():
    """A stranger in the same house or school, or anybody at all with a container, sends hundreds of wrong LOGINs a second, six for each cookie: the friend's
    game, which says its LOGIN six times in twelve seconds, gets in each time. With and without --shared, and after a new start, when no address is known."""
    for shared, stranger, forget in ((False, "10.0.0.9", False), (False, "10.0.0.8", True), (True, "10.0.0.8", False)):
        for rate in (300,):
            w = World(shared=shared, new_an_hour=1000)
            friend = Player(w, 1, ip="10.0.0.9")
            assert friend.login() == ts.OK
            rng, n, guesser, inside, tries = random.Random(rate), 0, Player(w, 2, ip=stranger), 0, 8

            def guesses(seconds):
                nonlocal n
                end = w.t + seconds
                while w.t < end:
                    if n % 6 == 0:
                        guesser.address = (stranger, rng.randrange(1024, 65536))
                        guesser.knock()
                    n += 1
                    w.send(ts.head(ts.LOGIN, 144) + guesser.nonce + guesser.stamp + bytes(4) + guesser.cookie + rng.randrange(1 << 768).to_bytes(96, "big"), guesser.address)
                    w.t += rng.expovariate(rate)
            guesses(5)
            for i in range(tries):
                if forget:
                    w.server.homes.clear()
                friend.address = ("10.0.0.9", 3000 + i)
                while not friend.knock():
                    guesses(1)
                packet = friend.login_packet()
                for wait in (0, 1, 1, 2, 2, 3):
                    guesses(wait)
                    r = w.send(packet, friend.address)
                    if r:
                        inside += friend.welcomed(r) == ts.OK
                        break
                guesses(3)
            assert inside == tries, (shared, stranger, rate, inside)
            assert Player(w, 3, ip=stranger).login() is None  # (and a right guess of the stranger's is met with silence)


def test_the_servers_key_file(tmp_path, capsys):
    path = str(tmp_path / "k.key")
    key = ts.open_key(path, {})
    assert len(key) == 32 and ts.open_key(path, {}) == key and (tmp_path / "k.key").stat().st_mode & 0o077 == 0 and not capsys.readouterr().out
    for bad in ("", "{", "[]", '{"key": 5}', '{"key": "ab"}', '{"key": "%s"}' % ("zz" * 32), "[" * 5000):
        (tmp_path / "k.key").write_text(bad)
        with pytest.raises(ts.Trouble):
            ts.open_key(path, {})
        assert (tmp_path / "k.key").read_text() == bad  # left as it is
    (tmp_path / "k.key").unlink()
    assert ts.open_key(path, {"a": 1}) != key and "Trust the server anew" in capsys.readouterr().out


def test_replays_and_forgeries():
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), b.login(), a.post(), b.post()
    old = a.packet(ts.POST, bytes(16) + make_card(5))
    reply = w.send(old, a.address)
    assert w.send(old, a.address) == reply  # lost on the way: the same bytes
    assert w.send(old, ("10.9.9.9", 1)) is None and w.send(old, b.address) is None
    a.post()
    assert w.send(old, a.address) is None and name(w.book.players[a.who()].card) == "P1"
    good = a.packet(ts.POST, bytes(16) + make_card(6))
    for i in range(len(good)):
        bad = bytearray(good)
        bad[i] ^= 1
        assert w.send(bytes(bad), a.address) is None
        w.t += 1
    b.counter = a.counter - 1
    forged = b.packet(ts.POST, bytes(16) + make_card(7))  # b's keys on a's session
    assert w.send(forged[:8] + good[8:16] + forged[16:], a.address) is None
    assert w.send(good, a.address)


def test_full_blocked_deleted():
    w = World(players=3, days=10)
    ps = [Player(w, n) for n in range(5)]
    assert [p.login() for p in ps[:4]] == [ts.OK] * 3 + [ts.FULL]
    [p.post() for p in ps[:3]]
    assert ps[0].login() == ts.OK  # who is known comes in
    ps[0].post()
    w.server.do("block", ps[0].who())
    assert ps[0].post() is None and ps[0].login() == ts.BLOCKED and w.book.players[ps[0].who()].card is None
    assert ps[3].login() == ts.OK  # and leaves a place
    w.server.do("delete", ps[0].who())
    assert ps[0].login() == ts.BLOCKED
    w.server.do("delete", ps[1].who())
    assert ps[1].who() not in w.book.players
    w.server.do("unblock", ps[0].who())
    assert ps[0].login() == ts.OK
    w.server.do("delete", "0" * 12)
    w.t += 11 * 86400
    assert ps[4].login() == ts.OK and list(w.book.players) == [ps[4].who()] and w.server.count() == 1


def test_a_player_has_the_card_deleted():
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), a.post(), b.login(), b.meet()
    packet = a.packet(ts.FORGET, bytes(16))
    reply = w.send(packet, a.address)
    assert a.open(reply, ts.DONE) == bytes(16) and w.send(packet, a.address) == reply
    assert a.who() not in w.book.players and not w.book.players[b.who()].met
    assert a.post()[0] == ts.FULL and a.who() not in w.book.players  # nothing comes back by itself


def test_limits_for_one_address():
    w = World(new_an_hour=5)
    assert sum(Player(w, n, ip="10.0.0.1").login() == ts.OK for n in range(12)) == 5
    assert Player(w, 50, ip="10.0.0.2").login() == ts.OK
    p = Player(w, 60, ip="10.0.0.3")
    assert 25 <= sum(p.knock() is not None for _ in range(500)) <= 35
    q = Player(w, 70, ip="10.0.0.4")
    q.login()
    assert sum(q.post() is not None for _ in range(100)) <= 11
    flood = [Player(w, n) for n in range(3000)]
    assert sum(p.knock() is not None for p in flood) == 3000
    flood = [Player(w, n) for n in range(3000, 9000)]
    assert sum(p.knock() is not None for p in flood) <= 2000 and Player(w, 50, ip="10.0.0.2").knock()  # where a player came from still gets an answer
    assert len(w.server.sessions) < 10 and len(w.server.used) < 20  # knocks leave nothing behind


def test_twenty_players_all_meet():
    w = World()
    ps = [Player(w, n) for n in range(20)]
    met = {p.n: [] for p in ps}
    for p in ps:
        p.login()
    for _ in range(260):
        for p in ps:
            card = p.meet()
            if card:
                met[p.n].append(name(card))
        w.t += 5
    assert all(sorted(m) == sorted("P%d" % n for n in range(20) if n != k) for k, m in met.items())


def test_bad_cards():
    w = World()
    p = Player(w, 1)
    p.login()
    good = make_card(1)
    for at, value in ((0x64, 2), (0x65, 11), (0x66, 32), (0x67, 32), (0x68, 6), (0x6B, 16), (0x10, 1), (0x26, 10), (2, 0x7F), (3, 0x3F), (0x11, 0xD8)):
        bad = bytearray(good)
        bad[at] = value
        p.card = bytes(bad)
        assert p.post()[0] == ts.BAD_CARD
        w.t += 1
    assert w.book.players[p.who()].card is None
    p.card = good[:0x16] + b"x" + good[0x17:0x5C] + b"\1\2" + bytes([9] * 6) + good[0x64:0x6C] + b"\7" * 20
    assert p.post()[0] == ts.OK and w.book.players[p.who()].card == good
    p.card = make_card(1, "m" * 26, "n" * 10)
    assert p.post()[0] == ts.OK
    for name_, message in (("n" * 11, ""), ("n", "m" * 27)):
        assert ts.clean_card(make_card(1, message, name_)) is None


def test_the_file(tmp_path):
    path = tmp_path / "book.json"
    w = World(path)
    a, b, c = Player(w, 1), Player(w, 2), Player(w, 3)
    a.login(), a.post(), b.login(), b.meet(), c.login()
    w.server.do("block", c.who())
    w.book.write()
    again = World(path)
    again.t = w.t
    assert {k: vars(p) for k, p in again.book.players.items()} == {k: dict(vars(p), next_card=0.0, met={i: [m[0], int(m[1]), m[2]] for i, m in p.met.items()}, seen=int(p.seen))
                                                                    for k, p in w.book.players.items()}
    b.w = c.w = again
    assert b.login() == ts.OK and b.post() == (ts.OK, None) and c.login() == ts.BLOCKED
    text = path.read_text()
    assert "10.0.0" not in text and PASSWORD not in text and path.stat().st_mode & 0o077 == 0
    d = json.loads(text)
    for broken in ("", "{", "[]", "{}", text[:200], json.dumps(dict(d, version=2)), json.dumps(dict(d, players={"../x": {}})), json.dumps(dict(d, salt="zz"))):
        path.write_text(broken)
        with pytest.raises(ts.BrokenFile):
            ts.Book(str(path))
        assert path.read_text() == broken  # left as it is


def test_cards_put_aside_are_never_lost(tmp_path):
    """A password changed with a typo, and changed again; and back."""
    path = str(tmp_path / "book.json")

    def visit(password, *who):
        book = ts.open_book(path, password)
        for w in who:
            book.players[w * 12] = ts.Player("k", 5.0)
        book.write()
        return sorted(book.players)
    assert visit("first password", "a", "b") == ["a" * 12, "b" * 12]
    assert visit("frist password") == [] and visit("third password") == []
    assert [f.name for f in tmp_path.iterdir() if ".old" in f.name] == ["book.json.old"]  # nothing empty is put aside
    assert visit("first password") == ["a" * 12, "b" * 12]
    assert visit("third password", "c") == ["c" * 12] and visit("fourth password", "d") == ["d" * 12] and visit("fifth password") == []
    (tmp_path / "book.json.old9").write_text("{")
    assert visit("third password") == ["c" * 12] and visit("fourth password") == ["d" * 12] and visit("first password") == ["a" * 12, "b" * 12]
    assert (tmp_path / "book.json.old9").read_text() == "{"


def test_words_are_safe_on_a_terminal():
    card = make_card(1, "\x9b2J\u202eab\x7f"[1:], "Sora")
    assert ts.words(make_card(1, "A\u202eB\u200b\u0085\x1bC"), 0x26, 26) == "A?B???C" and ts.words(card, 0x10, 10) == "Sora"


def test_settings_and_orders(tmp_path, capsys):
    class Args:
        port = None
    ini = tmp_path / "s.ini"
    password, port, players, days, new = ts.settings(str(ini), Args)
    assert len(password) == 14 and port == ts.PORT and (players, days, new) == (100, 60, 10) and password not in capsys.readouterr().out
    assert ts.settings(str(ini), Args)[0] == password and ini.stat().st_mode & 0o077 == 0
    for bad in ("", "[server]\n", "[server]\npassword = short\n", "[server]\npassword = long enough\nport = x\n", "[server]\npassword = long enough\nplayers = 0\n",
                "[server]\npassword = %s\n" % ("x" * 64)):
        ini.write_text(bad)
        with pytest.raises(ts.Trouble):
            ts.settings(str(ini), Args)
    path = str(tmp_path / "b.json")
    book = ts.open_book(path, "first password")
    book.players["02aabbccddee"] = ts.Player("k", 1.0)
    book.write()
    assert ts.open_book(path, "first password").players and not ts.open_book(path, "other password").players
    assert (tmp_path / "b.json.old").exists()
    assert ts.main(["--dir", str(tmp_path), "delete", "nonsense; rm"]) == 1
    w = World()
    p = Player(w, 1)
    p.login()
    capsys.readouterr()
    assert ts.main(["--dir", str(tmp_path), "delete", "Nobody\x1b[2J"]) == 1 and '"Nobody?[2J"' in capsys.readouterr().err
    assert ts.main(["--dir", str(tmp_path), "delete", p.who()]) == 0
    orders = tmp_path / "khrevita_tag_server.todo"
    with orders.open("a") as f:
        f.write("delete ../../x\n\0\nblock\n")
    ts.take_orders(w.server, str(orders))
    assert not w.book.players and not orders.exists()


# --- the window ---


def test_what_the_window_says():
    """Names there, numbers in the log; nothing a player writes does more than stand there."""
    w = World(window=True)
    a, b = Player(w, 1, card=make_card(1, name="Kairi")), Player(w, 2, card=make_card(2, name="\u202eSora"))
    for p in (a, b):
        p.login(), p.post()
    assert a.meet() is not None and a.login() == ts.OK
    w.send(a.packet(ts.BYE, bytes(16)), a.address)
    assert w.lines[:3] == ["Somebody new is here.", "Kairi left a first card.", "Somebody new is here."] and "Kairi has got ?Sora's card." in w.lines and "Kairi has left." == w.lines[-1]
    a.login()
    assert w.lines[-1] == "Kairi is here."
    guess(w, "10.5.5.5", 20)
    assert w.lines[-1] == "Blocked an address for 1 hour after too many wrong passwords: 10.5.5.5"
    assert all(c.isprintable() for line in w.lines for c in line) and a.who() not in " ".join(w.lines)
    w.t += 61
    w.server.sweep()
    assert "in the last minute" not in " ".join(w.lines)


def test_orders_typed_into_the_window(capsys):
    w = World(window=True)
    ps = [Player(w, 1, card=make_card(1, name="Kairi")), Player(w, 2, card=make_card(2, name="Sora")), Player(w, 3, card=make_card(3, name="sora"))]
    for p in ps:
        p.login(), p.post()

    def say(line):
        del w.lines[:]
        assert ts.typed(w.server, line, ["the password"]) is False
        return capsys.readouterr().out + "\n".join(w.lines)
    assert "here now" in say(" LIST ") and say("list").count("ora") == 2
    assert "Kairi is blocked" in say("block kairi") and ps[0].login() == ts.BLOCKED and "Kairi" in say("blocks") and "you blocked them" in say("list")
    assert "nothing to do" in say("block Kairi") and "may come in again" in say("unblock KAIRI") and ps[0].login() == ts.OK
    assert "or can look the same" in say("delete Sora") and ps[1].who() in w.book.players
    assert "is deleted" in say("delete " + ps[1].who()) and ps[1].who() not in w.book.players
    assert "There is no player" in say("block \x1b]0;x\x07") and "\x1b" not in say("block \x1b]0;x\x07") + say("\x1b[2J")
    assert "Who?" in say("block") and "the password" in say("info") and "block NAME" in say("help") and "Type help" in say("dance") and say("") == ""
    guess(w, "10.5.5.5", 20)
    assert "10.5.5.5" in say("blocks") and "may try again" in say("unblock 10.5.5.5") and "Nobody is blocked" in say("blocks")
    assert ts.typed(w.server, "stop", [])


def test_nobody_from_outside_is_told_once():
    w = World(window=True)
    Player(w, 1, ip="192.168.1.7").login(), Player(w, 2, ip="100.70.1.2").login()
    for _ in range(100):
        w.t += 61
        w.server.sweep()
    assert sum("Nobody from outside" in x for x in w.lines) == 1
    Player(w, 3, ip="8.8.8.8").login(), Player(w, 4, ip="9.9.9.9").login()
    assert sum("port forwarding works" in x for x in w.lines) == 1 and w.book.outside
    again = World(window=True, shared=True)
    again.t += 7200
    again.server.sweep()
    assert not again.lines  # (a container cannot know)


def test_names_that_look_alike(capsys):
    """Somebody called nearly like a friend: an order by name never hits the wrong one, whichever the host means."""
    for evil in ("\u039aairi", "Kairi\u034f", "Kairi\u115f", "Kairi\u1160", "Kairi\u2800", "Kairi\u3164", "Kairi\uffa0", "Kairi\u0301", "Ka\u0456ri", "Kalri", "KA1RI", "kairi", "Kairi"):
        for order in (1, -1):
            w = World(window=True)
            friend, troll = Player(w, 1, card=make_card(1, "the real friend", "Kairi")), Player(w, 2, card=make_card(2, "rude words", evil))
            for p in (friend, troll)[::order]:
                p.login(), p.post()
            for command in ("block", "delete"):
                ts.typed(w.server, command + " Kairi", [])
                said = capsys.readouterr().out
                assert friend.who() in said and troll.who() in said and "rude words" in said and "the real friend" in said, evil
            assert len(w.book.players) == 2 and not any(p.blocked for p in w.book.players.values())
            ts.typed(w.server, "list", [])
            shown = capsys.readouterr().out
            assert ts.plain(evil) or "*" in shown.splitlines()[1] + shown.splitlines()[2] and "go by the ID" in shown
            ts.typed(w.server, "block " + troll.who(), [])
            assert w.book.players[troll.who()].blocked and not w.book.players[friend.who()].blocked
            capsys.readouterr()
    w = World(window=True)
    for n, name_ in ((1, "Kairi"), (2, "Sora")):
        p = Player(w, n, card=make_card(n, name=name_))
        p.login(), p.post()
    ts.typed(w.server, "block kairi", [])
    assert "Kairi is blocked" in w.lines[-1]  # nobody else could be meant


def test_nothing_unseen_reaches_the_window():
    for c in "\u034f\u115f\u1160\u2800\u3164\uffa0\u0300\u20dd\ufe0f\u180b\u200b\u202e\u00ad\x1b\x9b":
        assert ts.harmless(c) == "?", hex(ord(c))
    assert ts.harmless("Zo\u00eb \u30bd\u30e9 \u041a") == "Zo\u00eb \u30bd\u30e9 \u041a"


def test_the_introduction():
    text = "\n".join(ts.introduction("pass word", 27260, "192.168.1.20"))
    assert "pass word" in text and "forward UDP port 27260 to 192.168.1.20" in text and ":27260" not in text
    text = "\n".join(ts.introduction("x", 27261, None))
    assert ":27261" in text and "None" not in text
    assert "nothing to forward" in "\n".join(ts.introduction("x", 27260, "8.8.8.8"))


def start(tmp_path, *more):
    return [sys.executable, str(ts.__file__), "--dir", str(tmp_path), "--bind", "127.0.0.1", *more]


def until(what, timeout=15):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if what():
            return True
        time.sleep(0.05)
    return False


def test_a_real_window(tmp_path):
    """In a terminal: the password is shown, orders are taken, and the window's end, too, writes the cards. Into a file: no password."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    ini = tmp_path / "khrevita_tag_server.ini"
    for how in ("stop", "close"):
        pid, fd = pty.fork()
        if pid == 0:
            signal.signal(signal.SIGHUP, signal.SIG_DFL)  # (nohup takes it away from all below it)
            os.execv(sys.executable, start(tmp_path, "--port", str(port)))
        said = []

        def heard(what):
            os.set_blocking(fd, False)
            try:
                said.append(os.read(fd, 65536).decode())
            except OSError:
                pass
            return what in "".join(said)
        assert until(lambda: heard("Type help")), said
        password = next(x for x in ini.read_text().splitlines() if x.startswith("password = "))[11:]
        assert password in "".join(said) and "forward UDP port %d to 127.0.0.1" % port in "".join(said)
        os.write(fd, b"blocks\nli")
        os.write(fd, b"st\n")
        assert until(lambda: heard("Nobody has a card") and heard("Nobody is blocked")), said
        (tmp_path / "khrevita_tag_server.json").unlink()
        if how == "stop":
            second = subprocess.run(start(tmp_path, "--port", str(port)), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            assert second.returncode == 1 and b"running already" in second.stdout and b"Errno" not in second.stdout
            assert not (tmp_path / "khrevita_tag_server.json").exists()  # it touched nothing
            os.write(fd, b"stop\n")
            assert until(lambda: heard("Stopped.")), said
        else:
            os.close(fd)
        assert os.waitpid(pid, 0)[1] == 0
        assert (tmp_path / "khrevita_tag_server.json").exists()
        if how == "stop":
            os.close(fd)
    with open(tmp_path / "log", "wb") as f:
        p = subprocess.Popen(start(tmp_path, "--port", str(port)), stdin=subprocess.DEVNULL, stdout=f, stderr=f)
    assert until(lambda: b"listening" in (tmp_path / "log").read_bytes())
    p.send_signal(signal.SIGTERM)  # (Ctrl+C is not heard by what a shell has started in its background, nor by its children)
    assert p.wait(10) == 0 and password.encode() not in (tmp_path / "log").read_bytes() and b"stopped" in (tmp_path / "log").read_bytes()


def test_the_log_without_pythons_buffer(tmp_path):
    """python -u and PYTHONUNBUFFERED, as containers often have it: the same lines."""
    with open(tmp_path / "log", "wb") as f:
        p = subprocess.Popen(start(tmp_path, "--port", "0"), stdin=subprocess.DEVNULL, stdout=f, stderr=f, env=dict(os.environ, PYTHONUNBUFFERED="1"))
    try:
        assert until(lambda: b"listening" in (tmp_path / "log").read_bytes()), (tmp_path / "log").read_bytes()
    finally:
        p.send_signal(signal.SIGTERM)
        assert p.wait(10) == 0
    assert b"stopped" in (tmp_path / "log").read_bytes() and b"Traceback" not in (tmp_path / "log").read_bytes()


def test_a_window_that_stands_still(tmp_path, monkeypatch):
    """Ctrl+S, or a click into the window on Windows: friends must not notice, and the server must end when told to."""
    real_curve(monkeypatch)
    ini = tmp_path / "khrevita_tag_server.ini"
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    ini.write_text("[server]\npassword = %s\nnew_an_hour = 1000\n" % PASSWORD)
    pid, fd = pty.fork()
    if pid == 0:
        os.execv(sys.executable, start(tmp_path, "--port", str(port)))
    said = b""
    while b"Type help" not in said:
        said += os.read(fd, 65536)
    time.sleep(0.3)
    os.write(fd, b"\x13")
    time.sleep(0.3)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    s.connect(("127.0.0.1", port))
    s.settimeout(3)

    class Line:  # (Player's world, over a real socket)
        @staticmethod
        def send(data, address):
            s.send(data)
            return s.recv(2048)
    try:
        for n in range(8):
            assert Player(Line, n).login() == ts.OK
    finally:
        s.close()
        os.kill(pid, signal.SIGTERM)
    ended = until(lambda: os.waitpid(pid, os.WNOHANG)[0] == pid, 8)
    if not ended:
        os.kill(pid, signal.SIGKILL)
        os.waitpid(pid, 0)
    os.close(fd)
    assert ended and len(json.loads((tmp_path / "khrevita_tag_server.json").read_text())["players"]) == 8


def test_no_output_at_all(tmp_path):
    """As with Windows' pythonw, which has neither window nor output."""
    (tmp_path / "khrevita_tag_server.ini").write_text("[server]\npassword = %s\n" % PASSWORD)
    code = "import runpy, sys; sys.stdout = sys.stderr = sys.stdin = None; sys.argv = sys.argv[1:]; runpy.run_path(sys.argv[0], run_name='__main__')"
    p = subprocess.Popen([sys.executable, "-c", code] + start(tmp_path, "--port", "0")[1:], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    assert until(lambda: (tmp_path / "khrevita_tag_server.key").exists())
    time.sleep(0.5)
    assert p.poll() is None
    p.send_signal(signal.SIGTERM)
    said = p.communicate(timeout=10)[0]
    assert p.returncode == 0 and not said, said


def test_the_printer_forgets_rather_than_waits():
    go, out = ts.threading.Event(), []

    def slow(text):
        go.wait(5)
        out.append(text)
    p = ts.Printer(slow, most=10)
    begun = time.monotonic()
    for n in range(100):
        p.say(str(n))
    assert time.monotonic() - begun < 1
    go.set()
    assert until(lambda: p.lines.empty())
    p.say("last")
    p.end()
    assert "last\n" in out[-1] and "lines are missing here" in "".join(out) and len(out) <= 12


def test_troubles_say_what_to_do(tmp_path, capsys):
    at = ["--dir", str(tmp_path), "--bind", "127.0.0.1", "--port", "1"]
    ini, book = tmp_path / "khrevita_tag_server.ini", tmp_path / "khrevita_tag_server.json"

    def trouble(argv=at):
        assert ts.main(argv) == 1
        text = capsys.readouterr().err
        assert not any(x in text for x in ("Error", "Errno", "Traceback", "None")), text
        return text
    for text, part in (("port = 5", "[server]"), ("[server]\npassword = correct horse\nport = many", "number from 1 to 65535"), ("[server]\npassword = short", "8 to 63")):
        ini.write_text(text)
        assert part in trouble(at[:-2])
    ini.write_bytes(b"\xff\xfe\0")
    assert "not a text file" in trouble()
    ini.write_text("[server]\npassword = correct horse\n")
    if os.geteuid():
        assert "above 1024" in trouble()
    assert "does not have the address" in trouble(["--dir", str(tmp_path), "--bind", "203.0.113.1", "--port", "27999"])
    book.write_text("{")
    assert "another name" in trouble(at[:-1] + ["28999"]) and book.read_text() == "{"
    if os.geteuid():
        closed = tmp_path / "closed"
        closed.mkdir()
        closed.chmod(0o500)
        assert "folder of your own" in trouble(["--dir", str(closed), "--port", "28999"])


def test_an_old_python_is_told_so():
    """The file has to be readable for any old Python up to that sentence, and a Python reads a file whole before it does anything."""
    source = Path(ts.__file__).read_text()
    tree = ast.parse(source, feature_version=(3, 4))
    assert source.isascii() if hasattr(source, "isascii") else True
    calls = {id(a) for n in ast.walk(tree) if isinstance(n, ast.Call) for a in n.args[-1:]}
    assert not [n.lineno for n in ast.walk(tree) if isinstance(n, (ast.JoinedStr, ast.AnnAssign, ast.AsyncFunctionDef, ast.Nonlocal)) or isinstance(n, ast.Starred) and id(n) not in calls]
    said = subprocess.run([sys.executable, "-c", "import sys; sys.version_info = (3, 6, 1); exec(compile(open(sys.argv[1]).read(), 'x', 'exec'))", ts.__file__],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, stdin=subprocess.DEVNULL)
    assert said.returncode == 1 and b"it is 3.6. Get the current one from https://www.python.org/downloads/" in said.stdout and not said.stderr


def test_hostile_packets():
    """Anything at all, from outside and from a member with the password: never an exception, never more back than came."""
    rng = random.Random(5)
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), b.login()
    known = [a.packet(ts.POST, bytes(16) + a.card), b.login_packet(), ts.head(ts.HELLO, 96) + bytes(88)]
    for n in range(60000):
        kind = rng.randrange(4)
        if kind == 0:
            data = random_bytes(rng.randrange(300), rng)
        elif kind == 1:
            k = rng.randrange(12)
            data = ts.head(k, ts.SIZES.get(k, rng.randrange(65536))) + random_bytes(max(0, ts.SIZES.get(k, 99) - 8 - rng.randrange(2)), rng)
        elif kind == 2:
            data = bytearray(rng.choice(known))
            for _ in range(rng.randrange(1, 5)):
                data[rng.randrange(len(data))] = rng.randrange(256)
            data = bytes(data[:rng.randrange(len(data) + 1)] if rng.randrange(8) == 0 else data)
        else:  # the password known, the contents not as they should be
            plain = bytearray(bytes(8) + b"\1" + bytes(7) + a.card)
            for _ in range(rng.randrange(20)):
                plain[rng.randrange(144)] = rng.randrange(256)
            data = a.packet(ts.POST, bytes(plain)) if rng.randrange(2) else a.packet(rng.choice((ts.FORGET, ts.BYE, ts.POST)), random_bytes(rng.choice((16, 144)), rng))
        w.send(data, rng.choice((a.address, b.address, ("10.7.%d.%d" % (rng.randrange(256), rng.randrange(256)), rng.randrange(1, 65536)))))
        w.t += rng.random()
        if n % 50 == 0:
            w.server.sweep()
        if n % 200 == 0:
            a.login()
        for p in w.book.players.values():
            assert p.card is None or ts.clean_card(p.card) == p.card
    assert len(w.server.sessions) <= 3 and len(w.book.players) <= 3
    w.t += 100
    assert a.login() == ts.OK and a.post()[0] == ts.OK
