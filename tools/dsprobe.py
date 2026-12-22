"""Watching two places in the emulated DS (docs/port/oracle.md "The ground mover's byte").

MoveActorAndSnapToGround_02037870 leaves the byte at query + 0x3e unset before its first collision query (the port sets
it: port/patches/arm9/MoveActorAndSnapToGround_02037870.patch). This logs what it holds at that call (the blx at
0x02037af4), and the value ResolveCollisionTreeContacts_01ffb4f8 (ITCM) goes by when, during that query, it meets a moving
target (0x01ffbf50: InitMoverFromParams_02033428 copied the byte to mover + 0x7d; no other code of this query reads it).

Both places are sent through a few instructions in the end of ITCM, which no arena allocation reaches in practice (checked
to be zero when installed; the movie decoder borrows ITCM and gives it back: reads during a movie are skipped). They keep what they need beside themselves and never store to the stack: the byte is
leftover stack, and a store below sp would change the leftovers."""
import struct

CALL, TARGET, READ = 0x02037AF4, 0x020351CC, 0x01FFBF50
READ_CODE = struct.pack("<I", 0xE5DA007D)  # ldrb r0, [sl, #0x7d]
BASE = 0x01FFFEC0
RING = 16
# SAVE: r2 r3 r4 lr, count, flag, zero reads, nonzero reads, the last nonzero value, the ring
COUNT, FLAG, ZERO, NONZERO, LAST, RING_AT = 16, 20, 24, 28, 32, 36
HOOK1 = [0xE59FC000, 0xE88C401C,  # ldr r12, =SAVE; stm r12, {r2, r3, r4, lr}
         0xE59C2000 | COUNT,  # ldr r2, [r12, #COUNT]
         0xE5D1303E,  # ldrb r3, [r1, #0x3e]     the byte
         0xE1833404,  # orr r3, r3, r4, lsl #8   the actor (r4 at the call)
         0xE2024000 | RING - 1,  # and r4, r2, #15
         0xE08C4104,  # add r4, r12, r4, lsl #2
         0xE5843000 | RING_AT,  # str r3, [r4, #RING_AT]
         0xE2822001, 0xE58C2000 | COUNT,  # add r2, r2, #1; str r2, [r12, #COUNT]
         0xE3A03001, 0xE58C3000 | FLAG,  # mov r3, #1; str r3, [r12, #FLAG]
         0xE89C001C,  # ldm r12, {r2, r3, r4}
         0xE59FE000, 0xE59FF000,  # ldr lr, =AFTER; ldr pc, =TARGET
         0xE59FC000, 0xE3A03000, 0xE58C3000 | FLAG,  # AFTER: the flag off
         0xE59CF00C]  # ldr pc, [r12, #12]
HOOK2 = [0xE5DA007D, 0xE59FC000,  # ldrb r0, [sl, #0x7d]; ldr r12, =SAVE
         0xE59C1000 | FLAG, 0xE3510000, 0x0A000006,  # not in that query: skip seven
         0xE3500000,  # cmp r0, #0
         0x028C2000 | ZERO, 0x128C2000 | NONZERO,  # addeq/addne r2, r12, #...
         0xE5923000, 0xE2833001, 0xE5823000,  # one more
         0x158C0000 | LAST,  # strne r0, [r12, #LAST]
         0xE3500000, 0xE12FFF1E]  # cmp r0, #0; bx lr


def _assemble():
    code = HOOK1 + HOOK2
    n1, end = len(HOOK1), len(code)
    save = BASE + 4 * (end + 3)
    pool = [save, BASE + 4 * 15, TARGET]
    for at, lit in ((0, 0), (13, 1), (14, 2), (15, 0), (n1 + 1, 0)):
        code[at] |= 4 * (end + lit) - 4 * at - 8
    return struct.pack("<%dI" % (end + 3), *code, *pool), save, BASE + 4 * n1


CODE, SAVE, HOOK2_AT = _assemble()
assert SAVE + RING_AT + 4 * RING <= 0x02000000


def _blx(at, to):
    off = to - ((at + 4) & ~3)
    return struct.pack("<HH", 0xF000 | (off >> 12) & 0x7FF, 0xE800 | (off >> 1) & 0x7FE)


class MoverByte:
    """Install once the game's code is in memory (any frame after the boot's first), then call `read` every frame."""

    def __init__(self, ds):
        self.ds = ds
        if ds.peek(CALL, 4) != _blx(CALL, TARGET) or ds.peek(READ, 4) != READ_CODE:
            raise RuntimeError("the code at 0x%08x is not as expected (yet)" % CALL)
        if any(ds.peek(BASE, SAVE + RING_AT + 4 * RING - BASE)):
            raise RuntimeError("the end of ITCM is in use")
        ds.poke(BASE, CODE)
        ds.poke(CALL, _blx(CALL, BASE))
        ds.poke(READ, struct.pack("<I", 0xEB000000 | (HOOK2_AT - READ - 8) >> 2 & 0xFFFFFF))  # bl
        self.seen, self.missed, self.moving = 0, 0, (0, 0, 0)

    def read(self):
        """The calls since the last read: [(actor's address, byte)]; `moving` becomes the reads so far that met a moving
        target with the byte (zero, nonzero, the last nonzero value)."""
        if self.ds.peek(BASE, len(CODE)) != CODE:
            return []
        raw = struct.unpack("<%dI" % (5 + RING), self.ds.peek(SAVE + COUNT, 4 * (5 + RING)))
        self.moving = raw[2:5]
        new = raw[0] - self.seen
        self.missed += max(0, new - RING)
        out = [raw[5 + i % RING] for i in range(max(self.seen, raw[0] - RING), raw[0])]
        self.seen = raw[0]
        return [(0x02000000 | v >> 8, v & 0xFF) for v in out]
