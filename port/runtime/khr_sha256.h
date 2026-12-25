/* SHA-256 (FIPS 180-4), HMAC (RFC 2104) and one PBKDF2 block (RFC 8018), for Tag Mode's server (khr_post.c). Our own code. */
#ifndef KHR_SHA256_H
#define KHR_SHA256_H

#include <stdint.h>

typedef struct {
    uint32_t state[8];
    uint32_t size; /* bytes so far: nothing here comes near 4 GiB */
    uint8_t block[64];
} KhrSha256;
void khr_sha256_begin(KhrSha256 *s);
void khr_sha256_add(KhrSha256 *s, const void *data, unsigned int size);
void khr_sha256_end(KhrSha256 *s, uint8_t out[32]);

/* A key made ready: the states after its two pads. */
typedef struct {
    uint32_t inner[8], outer[8];
} KhrHmacKey;
void khr_hmac_key(KhrHmacKey *k, const void *key, unsigned int size);
typedef struct {
    KhrSha256 s;
    const KhrHmacKey *key;
} KhrHmac;
void khr_hmac_begin(KhrHmac *h, const KhrHmacKey *k);
void khr_hmac_add(KhrHmac *h, const void *data, unsigned int size);
void khr_hmac_end(KhrHmac *h, uint8_t out[32]);

/* PBKDF2-HMAC-SHA256's first block, some rounds at a time, so that the game's thread never waits for all of them. */
typedef struct {
    KhrHmacKey key;
    uint8_t u[32], out[32]; /* out: the result once `left` is 0 */
    unsigned int left;
} KhrPbkdf2;
void khr_pbkdf2_begin(KhrPbkdf2 *p, const void *password, unsigned int size, const void *salt, unsigned int salt_size, unsigned int rounds);
int khr_pbkdf2_step(KhrPbkdf2 *p, unsigned int rounds); /* 1 when it is done */

/* Whether they are the same, in a time that does not say where they differ. */
int khr_same_secret(const uint8_t *a, const uint8_t *b, unsigned int size);

#endif
