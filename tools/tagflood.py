#!/usr/bin/env python3
"""The Tag Mode server under a flood, on this machine alone (docs/port/avatar_sector.md "Under a flood").

    python3 tools/tagflood.py [--server <another copy of khrevita_tag_server.py>] [--seconds 6] [--kinds hello ...]

One process sends as fast as it can to a server started for the purpose, from many of this machine's own addresses (127.x.x.x, Linux only), while a
friend who was there before and one who never was come in as the game does (the same packet again after 1, 1, 2, 2, 3, 3 s) and ask for a card. A line for each kind:
  none     no flood
  junk     bytes that are no packets of ours
  hello    HELLO from addresses never seen
  forged   LOGIN with a cookie that is none
  guess    wrong passwords from one address, with real cookies, as many as it can
  house    wrong LOGINs, six for each cookie, from the friend's own address, as many as it can
  logins   somebody with the password, from a hundred addresses: logins that pass for right until the server has done its costly part
  member   a player with the password who asks without a pause and logs in again whenever put out
Nothing but localhost is ever sent to. A bit more than a minute, two busy processes."""
import argparse
import hashlib
import importlib.util
import multiprocessing
import os
import re
import secrets
import signal
import socket
import statistics
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PASSWORD = "purple-otter-canoe"
KINDS = ["none", "junk", "hello", "forged", "guess", "house", "logins", "member"]


def load(path):
    spec = importlib.util.spec_from_file_location("tag_server", path)
    ts = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ts)
    return ts


class Friend:
    def __init__(self, ts, port, n, ip, password=PASSWORD):
        self.ts, self.n, self.password, self.room = ts, n, password, None
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind((ip, 0))
        self.s.connect(("127.0.0.1", port))

    def ask(self, packet, waits=(1, 1, 2, 2, 3, 3)):
        for wait in waits:
            self.s.send(packet)
            self.s.settimeout(wait)
            try:
                return self.s.recv(2048)
            except OSError:
                pass
        return None

    def login_packet(self, r):
        ts, nonce, stamp, cookie, salt, server = self.ts, r[8:24], r[24:28], r[32:48], r[48:64], r[64:]
        self.room = self.room or ts.room_key(self.password, salt)
        self.name, self.counter = cookie[:8], 0
        self.passing, self.lasting = secrets.token_bytes(32), hashlib.sha256(b"%d" % self.n).digest()
        p = ts.head(ts.LOGIN, 144) + nonce + stamp + bytes(4) + cookie + ts.public(self.passing)
        first = ts.first_key(self.room, p, salt, server, ts.x25519(self.passing, server))
        p += ts.Keys(first, b"c").stream(ts.public(self.lasting), 0)
        self.second = ts.second_key(first, p, ts.x25519(self.lasting, server))
        p += ts.Keys(self.second, b"c").sign(p)
        self.asked = p + ts.gate(self.room, p)
        return self.asked

    def welcomed(self, r):
        ts = self.ts
        self.up, self.down = ts.session_keys(self.second, self.asked, r[24:56], ts.x25519(self.passing, r[24:56]), ts.x25519(self.lasting, r[24:56]))
        return self.down.good(r) and self.down.stream(r[56:72], 0)[0] == ts.OK

    def login(self):
        r = self.ask(self.ts.head(self.ts.HELLO, 96) + secrets.token_bytes(16) + bytes(72))
        r = r and self.ask(self.login_packet(r))
        return r and self.welcomed(r)

    def question(self, want=1):
        card = bytearray(128)
        card[0] = self.n % 16
        card[0x10:0x14] = ("%02d" % (self.n % 100)).encode("utf-16-le")
        self.counter += 1
        return self.up.seal(self.ts.POST, self.name, self.counter, bytes(8) + bytes([want]) + bytes(7) + bytes(card))

    def card(self):
        r = self.ask(self.question())
        return bool(r and self.down.stream(r[24:-16], self.counter)[1])


def flood(path, port, kind, seconds, sent):
    ts, end, n = load(path), time.monotonic() + seconds, 0
    if kind in ("junk", "hello", "forged"):
        socks = []
        for i in range(200):
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.bind(("127.9.%d.%d" % (i // 200, i % 200 + 1), 0))
            s.connect(("127.0.0.1", port))
            s.setblocking(False)
            socks.append(s)
        packets = [{"junk": secrets.token_bytes(64), "hello": ts.head(ts.HELLO, 96) + secrets.token_bytes(16) + bytes(72),
                    "forged": ts.head(ts.LOGIN, 144) + secrets.token_bytes(16) + struct.pack("<II", int(time.monotonic()), 0) + secrets.token_bytes(112)}[kind] for _ in range(100)]
        while time.monotonic() < end:
            for p in packets:
                n += 1
                try:
                    socks[n % 200].send(p)
                except OSError:
                    pass
    elif kind == "house":
        doors = [Friend(ts, port, 7, "127.0.0.2") for _ in range(100)]
        while time.monotonic() < end:
            for me in doors:
                r = me.ask(ts.head(ts.HELLO, 96) + secrets.token_bytes(16) + bytes(72), (0.02,))
                n += 1
                for _ in range(6 if r else 0):
                    me.s.send(ts.head(ts.LOGIN, 144) + r[8:28] + bytes(4) + r[32:48] + secrets.token_bytes(96))
                    n += 1
    elif kind == "logins":
        ready = []
        for i in range(100):
            me = Friend(ts, port, 7, "127.9.0.%d" % (i + 1))
            r = me.ask(ts.head(ts.HELLO, 96) + secrets.token_bytes(16) + bytes(72), (0.2,))
            if r:
                me.room = ready[0][0].room if ready else None
                p = me.login_packet(r)[:80]
                ready.append((me, [p + junk + ts.gate(me.room, p + junk) for junk in (secrets.token_bytes(48) for _ in range(100))]))
        while time.monotonic() < end:
            for i in range(100):
                for me, packets in ready:
                    n += 1
                    try:
                        me.s.send(packets[i])
                    except OSError:
                        pass
    else:
        me = Friend(ts, port, 7, "127.9.9.9", PASSWORD if kind == "member" else "wrong password")
        while time.monotonic() < end:
            r = me.ask(ts.head(ts.HELLO, 96) + secrets.token_bytes(16) + bytes(72), (0.05,))
            n += 1
            if not r or r[5] != ts.CHALLENGE:
                continue
            for _ in range(1 if kind == "member" else 200):
                me.password, me.room = secrets.token_hex(4) if kind == "guess" else PASSWORD, secrets.token_bytes(32) if kind == "guess" else me.room
                packet = me.login_packet(r)
                me.s.send(packet)
                n += 1
            if kind == "member":
                r = me.ask(packet, (0.1,))
                if not r or len(r) != 88 or not me.welcomed(r):
                    continue
                me.s.settimeout(0.05)
                for _ in range(300):
                    me.s.send(me.question())
                    n += 1
        me.s.close()
    sent.value = n


def proc(pid, port):
    """CPU seconds, memory now, packets the system dropped before the server could read them."""
    stat = Path("/proc/%d/stat" % pid).read_text().rsplit(")", 1)[1].split()
    rss = int(re.search(r"VmRSS:\s+(\d+)", Path("/proc/%d/status" % pid).read_text())[1]) / 1024
    drops = sum(int(x.split()[-1]) for x in Path("/proc/net/udp").read_text().splitlines()[1:] if x.split()[1].endswith(":%04X" % port))
    return (int(stat[11]) + int(stat[12])) / os.sysconf("SC_CLK_TCK"), rss, drops


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--server", type=Path, default=ROOT / "server/khrevita_tag_server.py")
    ap.add_argument("--seconds", type=float, default=6)
    ap.add_argument("--kinds", nargs="+", choices=KINDS, default=KINDS)
    a = ap.parse_args()
    ts = load(a.server)
    print("%-7s %10s %10s %6s %7s  %-20s %s" % ("flood", "sent/s", "handled/s", "CPU", "memory", "friend: in, card", "a new player: in"))
    for kind in a.kinds:
        with tempfile.TemporaryDirectory() as d:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.bind(("127.0.0.1", 0))
            port = s.getsockname()[1]
            s.close()
            Path(d, "khrevita_tag_server.ini").write_text("[server]\npassword = %s\nport = %d\n" % (PASSWORD, port))
            log = open(Path(d, "log"), "w+")
            server = subprocess.Popen([sys.executable, str(a.server), "--dir", d, "--bind", "127.0.0.1"], stdout=log, stderr=log, stdin=subprocess.DEVNULL)
            try:
                while "listening" not in Path(d, "log").read_text():
                    time.sleep(0.05)
                    if server.poll() is not None:
                        sys.exit(Path(d, "log").read_text())
                other = Friend(ts, port, 1, "127.0.0.3")
                assert other.login() and not other.card()
                friend = Friend(ts, port, 2, "127.0.0.2")
                assert friend.login()
                sent = multiprocessing.Value("q", 0)
                cpu, _, drops = proc(server.pid, port)
                begun = time.monotonic()
                f = multiprocessing.Process(target=flood, args=(a.server, port, kind, a.seconds, sent))
                if kind != "none":
                    f.start()
                time.sleep(0.5)
                took, cards, failed, new = [], 0, 0, None
                while time.monotonic() - begun < a.seconds - 0.5:
                    t = time.monotonic()
                    if friend.login():
                        took.append(time.monotonic() - t)
                        cards += friend.card()
                    else:
                        failed += 1
                    if new is None:
                        t = time.monotonic()
                        new = "%.2f s" % (time.monotonic() - t) if Friend(ts, port, 3, "127.0.0.4").login() else "no"
                    time.sleep(0.3)
                if kind != "none":
                    f.join()
                lasted = time.monotonic() - begun
                cpu2, rss, drops2 = proc(server.pid, port)
                handled = max(0, sent.value - (drops2 - drops))
                print("%-7s %10.0f %10.0f %5.0f%% %4.0f MB  %-20s %s" % (kind, sent.value / lasted, handled / lasted, 100 * (cpu2 - cpu) / lasted, rss, "%d of %d, %.2f s, %d cards" % (
                    len(took), len(took) + failed, statistics.median(took) if took else 0, cards), new), flush=True)
                if server.poll() is not None:
                    print("the server ended:", Path(d, "log").read_text())
            finally:
                server.send_signal(signal.SIGTERM)
                server.wait()
                log.close()
            for line in Path(d, "log").read_text().splitlines():
                if "blocked" in line or "held" in line or "very many" in line or "could not" in line:
                    print("        " + line[20:])


if __name__ == "__main__":
    main()
