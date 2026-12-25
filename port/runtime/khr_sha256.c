/* SHA-256, HMAC and PBKDF2 (khr_sha256.h), written from the standards; port/tests/post_test.c checks them on the published
 * examples. Bytes are read one by one: nothing has to be aligned. */
#include "khr_sha256.h"

#include <string.h>

static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
static const uint32_t k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static uint32_t ror(uint32_t x, int n)
{
    return x >> n | x << (32 - n);
}

static void compress(uint32_t state[8], const uint8_t *block)
{
    uint32_t w[16], a = state[0], b = state[1], c = state[2], d = state[3], e = state[4], f = state[5], g = state[6], h = state[7];
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)block[i * 4] << 24 | (uint32_t)block[i * 4 + 1] << 16 | (uint32_t)block[i * 4 + 2] << 8 | block[i * 4 + 3];
    for (i = 0; i < 64; i++) {
        uint32_t t1, t2;
        if (i >= 16) {
            const uint32_t x = w[(i - 15) & 15], y = w[(i - 2) & 15];
            w[i & 15] += (ror(x, 7) ^ ror(x, 18) ^ x >> 3) + w[(i - 7) & 15] + (ror(y, 17) ^ ror(y, 19) ^ y >> 10);
        }
        t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i & 15];
        t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    state[0] += a, state[1] += b, state[2] += c, state[3] += d, state[4] += e, state[5] += f, state[6] += g, state[7] += h;
}

void khr_sha256_begin(KhrSha256 *s)
{
    memcpy(s->state, start, sizeof start);
    s->size = 0;
}

void khr_sha256_add(KhrSha256 *s, const void *data, unsigned int size)
{
    const uint8_t *p = data;
    while (size) {
        const unsigned int have = s->size % 64, n = size < 64 - have ? size : 64 - have;
        memcpy(s->block + have, p, n);
        s->size += n;
        p += n;
        size -= n;
        if (s->size % 64 == 0)
            compress(s->state, s->block);
    }
}

static void put_state(uint8_t out[32], const uint32_t state[8])
{
    int i;
    for (i = 0; i < 32; i++)
        out[i] = (uint8_t)(state[i / 4] >> (24 - i % 4 * 8));
}

void khr_sha256_end(KhrSha256 *s, uint8_t out[32])
{
    const uint32_t size = s->size;
    static const uint8_t zeros[64] = {0};
    static const uint8_t one = 0x80;
    uint8_t length[8] = {0, 0, 0, (uint8_t)(size >> 29), (uint8_t)(size >> 21), (uint8_t)(size >> 13), (uint8_t)(size >> 5), (uint8_t)(size << 3)};
    khr_sha256_add(s, &one, 1);
    khr_sha256_add(s, zeros, (56 + 64 - s->size % 64) % 64);
    khr_sha256_add(s, length, 8);
    put_state(out, s->state);
}

void khr_hmac_key(KhrHmacKey *key, const void *data, unsigned int size)
{
    uint8_t pad[64] = {0};
    int i;
    if (size > 64) {
        KhrSha256 s;
        khr_sha256_begin(&s);
        khr_sha256_add(&s, data, size);
        khr_sha256_end(&s, pad);
    } else
        memcpy(pad, data, size);
    for (i = 0; i < 64; i++)
        pad[i] ^= 0x36;
    memcpy(key->inner, start, sizeof start);
    compress(key->inner, pad);
    for (i = 0; i < 64; i++)
        pad[i] ^= 0x36 ^ 0x5c;
    memcpy(key->outer, start, sizeof start);
    compress(key->outer, pad);
}

void khr_hmac_begin(KhrHmac *h, const KhrHmacKey *key)
{
    memcpy(h->s.state, key->inner, sizeof key->inner);
    h->s.size = 64;
    h->key = key;
}

void khr_hmac_add(KhrHmac *h, const void *data, unsigned int size)
{
    khr_sha256_add(&h->s, data, size);
}

void khr_hmac_end(KhrHmac *h, uint8_t out[32])
{
    uint8_t inner[32];
    khr_sha256_end(&h->s, inner);
    memcpy(h->s.state, h->key->outer, sizeof h->key->outer);
    h->s.size = 64;
    khr_sha256_add(&h->s, inner, 32);
    khr_sha256_end(&h->s, out);
}

void khr_pbkdf2_begin(KhrPbkdf2 *p, const void *password, unsigned int size, const void *salt, unsigned int salt_size, unsigned int rounds)
{
    static const uint8_t first[4] = {0, 0, 0, 1};
    KhrHmac h;
    khr_hmac_key(&p->key, password, size);
    khr_hmac_begin(&h, &p->key);
    khr_hmac_add(&h, salt, salt_size);
    khr_hmac_add(&h, first, 4);
    khr_hmac_end(&h, p->u);
    memcpy(p->out, p->u, 32);
    p->left = rounds - 1;
}

int khr_pbkdf2_step(KhrPbkdf2 *p, unsigned int rounds)
{
    int i;
    for (; p->left && rounds; p->left--, rounds--) {
        KhrHmac h;
        khr_hmac_begin(&h, &p->key);
        khr_hmac_add(&h, p->u, 32);
        khr_hmac_end(&h, p->u);
        for (i = 0; i < 32; i++)
            p->out[i] ^= p->u[i];
    }
    return p->left == 0;
}

int khr_same_secret(const uint8_t *a, const uint8_t *b, unsigned int size)
{
    unsigned int i;
    volatile uint8_t differ = 0;
    for (i = 0; i < size; i++)
        differ = (uint8_t)(differ | (a[i] ^ b[i]));
    return differ == 0;
}
