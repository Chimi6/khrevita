/* MATHi_SHA1ProcessBlock (func_0200ded0, original assembly): one SHA-1
 * compression. The context holds the five state words at +0 and the 64-byte
 * block at +0x14 (as the SDK's MATHSHA1Context); the block's words are read
 * big-endian. The game hashes each save slot with it (BeginSaveSlotWrite) and
 * checks the digest on load. */
#include "hal.h"

static u32 rol(u32 x, int n) { return (x << n) | (x >> (32 - n)); }

void func_0200ded0(u32 *ctx)
{
    const u8 *block = (const u8 *)(ctx + 5);
    u32 w[16], a = ctx[0], b = ctx[1], c = ctx[2], d = ctx[3], e = ctx[4], f, k, t;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (u32)block[i * 4] << 24 | (u32)block[i * 4 + 1] << 16 |
               (u32)block[i * 4 + 2] << 8 | block[i * 4 + 3];
    for (i = 0; i < 80; i++) {
        if (i >= 16)
            w[i & 15] = rol(w[(i - 3) & 15] ^ w[(i - 8) & 15] ^ w[(i - 14) & 15] ^ w[i & 15], 1);
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5a827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdcu;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6u;
        }
        t = rol(a, 5) + f + e + k + w[i & 15];
        e = d;
        d = c;
        c = rol(b, 30);
        b = a;
        a = t;
    }
    ctx[0] += a;
    ctx[1] += b;
    ctx[2] += c;
    ctx[3] += d;
    ctx[4] += e;
}
