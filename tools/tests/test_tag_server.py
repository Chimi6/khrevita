"""The Tag Mode server (server/khrevita_tag_server.py) without a network: a player in Python, a clock of the test's own, and
packets nobody should send. The game's side against the running server: tools/tagservertest.py."""
import hashlib
import importlib.util
import json
import random
import struct
from pathlib import Path

import pytest

spec = importlib.util.spec_from_file_location("tag_server", Path(__file__).resolve().parents[2] / "server/khrevita_tag_server.py")
ts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ts)

PASSWORD = "correct horse"


def random_bytes(n, rng=random):
    """randbytes, which Python 3.8 has not."""
    return bytes(rng.randrange(256) for _ in range(n))


@pytest.fixture(autouse=True)
def quick_password(monkeypatch):
    monkeypatch.setattr(ts, "ROUNDS", 10)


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

    def knock(self):
        self.nonce = random_bytes(16)
        r = self.w.send(ts.head(ts.HELLO, 64) + self.nonce + bytes(40), self.address)
        if r:
            assert len(r) == 64 and r[:8] == ts.head(ts.CHALLENGE, 64) and r[8:24] == self.nonce
            self.stamp, self.cookie, self.salt = r[24:28], r[32:48], r[48:]
        return r

    def login_packet(self):
        room = ts.room_key(self.password, self.salt)
        self.up, self.down = ts.session_keys(room, self.nonce, self.stamp, self.cookie, self.salt)
        key = ts.digest(b"secret %d" % self.n, b"player", room)[:16]
        p = ts.head(ts.LOGIN, 80) + self.nonce + self.stamp + bytes(4) + self.cookie + self.up.stream(key, 0)
        return p + self.up.sign(p)

    def login(self):
        assert self.knock()
        self.counter = 0
        r = self.w.send(self.login_packet(), self.address)
        return None if r is None else self.open(r, ts.WELCOME)[0]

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
        return self.w.book.name_of(hashlib.sha256(ts.digest(b"secret %d" % self.n, b"player", ts.room_key(self.password, self.salt))[:16]).hexdigest())


def name(card):
    return card[0x10:0x26].decode("utf-16-le").rstrip("\0")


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
    tried = sum(p.login() is None for _ in range(20))
    assert tried == 20 and not w.server.sessions and not w.book.players and w.server.counts["wrong passwords"] == 20
    for _ in range(20):
        w.t += 1
        p.login()
    assert w.server.counts["over a limit"] > 0
    good = Player(w, 2, ip=p.address[0])
    assert good.login() is None  # that address has to wait
    w.t += 60
    assert good.login() == ts.OK
    w.t += 61
    w.server.sweep()
    assert "wrong passwords" in w.lines[-1] and PASSWORD not in "".join(w.lines)


def test_wrong_passwords_lock_out_nobody_who_was_here():
    w = World()
    friend, new = Player(w, 1, ip="172.17.0.1"), Player(w, 2, ip="172.17.0.1")
    assert friend.login() == ts.OK
    w.t += 300
    guesser = Player(w, 3, password="wrong horse", ip="172.17.0.1")
    for _ in range(200):
        w.t += 0.5
        assert guesser.login() is None
    assert friend.login() == ts.OK
    assert new.login() is None  # as a wrong one: a guesser cannot tell
    w.t += 60
    assert new.login() == ts.OK


def test_all_from_one_address():
    w = World(new_an_hour=2, shared=True)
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
    assert w.send(packet, p.address) and w.send(packet, p.address)  # an answer that was lost is said again
    p.counter = 0
    assert p.post()[0] == ts.OK
    assert w.send(packet, p.address) is None  # but not once the session goes on
    first = next(iter(w.server.sessions.values()))
    w.send(p.packet(ts.BYE, bytes(16)), p.address)
    assert w.send(packet, p.address) in (None, w.server.used[p.cookie][3]) and not w.server.sessions and first.counter == 2
    w.start()  # another start of the server: other cookies
    assert w.send(packet, p.address) is None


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
    assert sum(p.knock() is not None for p in flood) <= 1000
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
    assert {k: vars(p) for k, p in again.book.players.items()} == {k: dict(vars(p), next_card=0.0, met={i: [m[0], int(m[1])] for i, m in p.met.items()}, seen=int(p.seen))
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
    assert ts.main(["--dir", str(tmp_path), "delete", p.who()]) == 0
    orders = tmp_path / "khrevita_tag_server.todo"
    with orders.open("a") as f:
        f.write("delete ../../x\n\0\nblock\n")
    ts.take_orders(w.server, str(orders))
    assert not w.book.players and not orders.exists()


def test_hostile_packets():
    """Anything at all, from outside and from a member with the password: never an exception, never more back than came."""
    rng = random.Random(5)
    w = World()
    a, b = Player(w, 1), Player(w, 2)
    a.login(), b.login()
    known = [a.packet(ts.POST, bytes(16) + a.card), b.login_packet(), ts.head(ts.HELLO, 64) + bytes(56)]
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
