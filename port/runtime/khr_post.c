/* Tag Mode's server from the player's side (khr_post.h; the packets in docs/port/avatar_sector.md "Over the internet").
 *
 * The player asks and the server answers, one question at a time; the same bytes are sent again until the answer comes, so
 * nothing else has to be put in order. HELLO brings a CHALLENGE with the server's lasting key; LOGIN proves the password and
 * the player's own lasting key, WELCOME the server's; the session's keys come from two passing ones as well, so that neither
 * the password nor a recording opens anything. Then POST leaves the player's card and brings MAIL, somebody's card or none.
 * From LOGIN on every packet is encrypted, authenticated and counted.
 *
 * Nothing from the network is believed: a packet counts only from the server's address and port, in its kind's exact size,
 * as the answer to the question under way; a card goes through khr_air_card. Without the password nobody gets as far as
 * that. No step waits: the name is looked up by another thread (host/net.h), the password's key is made in slices,
 * and of X25519 (third_party/monocypher.c, some milliseconds on a Vita) there is one a VBlank. */
#include "khr_post.h"

#include <string.h>

#include "../third_party/monocypher.h"

#define VERSION 2
#define HEAD 24 /* a sealed packet's */
#define HELLO_SIZE KHR_POST_HELLO_SIZE
#define LOGIN_SIZE KHR_POST_LOGIN_SIZE
#define WELCOME_SIZE KHR_POST_WELCOME_SIZE
#define PACKETS_A_STEP 32
#define ROUNDS_A_STEP 64
/* in VBlanks */
#define SECOND 60u
#define TRIES 6
#define POST_EVERY (5 * SECOND)
#define CARD_EVERY (45 * SECOND) /* whatever the server says (it goes by a minute): no more letters than that */

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void head(uint8_t *out, uint8_t type, unsigned int size)
{
    memcpy(out, "KhTS", 4);
    out[4] = VERSION;
    out[5] = type;
    out[6] = (uint8_t)size;
    out[7] = (uint8_t)(size >> 8);
}

static int is_head(const uint8_t *data, unsigned int size, uint8_t type, unsigned int right)
{
    uint8_t want[8];
    head(want, type, right);
    return size == right && memcmp(data, want, sizeof want) == 0;
}

static int due(const KhrPost *p, unsigned int tick)
{
    return (int32_t)(p->tick - tick) >= 0;
}

/* --- the address ---------------------------------------------------------------------------------------------------------- */

/* 1.2.3.4 in the packet's order; 0 when it is not one that a machine can have */
static uint32_t ipv4(const char *s)
{
    uint8_t b[4];
    uint32_t ip;
    int i;
    for (i = 0; i < 4; i++) {
        unsigned int v = 0, digits = 0;
        for (; *s >= '0' && *s <= '9' && digits < 4; s++, digits++)
            v = v * 10 + (unsigned int)(*s - '0');
        if (!digits || digits > 3 || v > 255 || *s != (i < 3 ? '.' : 0))
            return 0;
        s++;
        b[i] = (uint8_t)v;
    }
    memcpy(&ip, b, 4);
    return ip;
}

static int usable(uint32_t ip)
{
    uint8_t b[4];
    memcpy(b, &ip, 4);
    return b[0] != 0 && b[0] < 224; /* not "this network", a group or everybody */
}

int khr_post_address(const char *text, char host[96], uint16_t *port)
{
    const char *p = text;
    unsigned int n = 0;
    uint32_t number = 0;
    int letters = 0;
    while (*p == ' ')
        p++;
    for (; *p && *p != ':' && *p != ' '; p++) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_') || n >= 95)
            return 0;
        letters |= !((c >= '0' && c <= '9') || c == '.');
        host[n++] = c;
    }
    host[n] = 0;
    *port = KHR_POST_PORT;
    if (*p == ':') {
        const char *digits = ++p;
        for (; *p >= '0' && *p <= '9' && p - digits < 5; p++)
            number = number * 10 + (uint32_t)(*p - '0');
        if (p == digits || number == 0 || number > 65535)
            return 0;
        *port = (uint16_t)number;
    }
    while (*p == ' ')
        p++;
    return *p == 0 && n > 0 && (letters || (ipv4(host) && usable(ipv4(host))));
}

/* --- sealed packets ------------------------------------------------------------------------------------------------------- */

void khr_post_keys(KhrPostKeys *k, const KhrHmacKey *session, char side)
{
    char label[5] = {side, ' ', 'm', 'a', 'c'};
    uint8_t key[32];
    KhrHmac h;
    khr_hmac_begin(&h, session);
    khr_hmac_add(&h, label, 5);
    khr_hmac_end(&h, key);
    khr_hmac_key(&k->mac, key, 32);
    memcpy(label + 2, "enc", 3);
    khr_hmac_begin(&h, session);
    khr_hmac_add(&h, label, 5);
    khr_hmac_end(&h, key);
    khr_hmac_key(&k->stream, key, 32);
    memset(key, 0, sizeof key);
}

/* Encrypts and decrypts: HMAC as a stream, block by block. A key and a counter never serve two texts (a packet said again is
 * the same packet). */
static void stream(uint8_t *data, unsigned int size, uint32_t counter, const KhrPostKeys *k)
{
    unsigned int i;
    uint8_t block[32], at[8];
    for (i = 0; i < size; i++) {
        if (i % 32 == 0) {
            KhrHmac h;
            put32(at, counter);
            put32(at + 4, i / 32);
            khr_hmac_begin(&h, &k->stream);
            khr_hmac_add(&h, at, 8);
            khr_hmac_end(&h, block);
        }
        data[i] ^= block[i % 32];
    }
}

static void mac_of(uint8_t out[32], const uint8_t *data, unsigned int size, const KhrPostKeys *k)
{
    KhrHmac h;
    khr_hmac_begin(&h, &k->mac);
    khr_hmac_add(&h, data, size);
    khr_hmac_end(&h, out);
}

unsigned int khr_post_seal(uint8_t *out, uint8_t type, const uint8_t session[8], uint32_t counter, unsigned int size, const KhrPostKeys *k)
{
    uint8_t mac[32];
    head(out, type, HEAD + size + KHR_POST_MAC);
    memcpy(out + 8, session, 8);
    put32(out + 16, counter);
    put32(out + 20, 0);
    stream(out + HEAD, size, counter, k);
    mac_of(mac, out, HEAD + size, k);
    memcpy(out + HEAD + size, mac, KHR_POST_MAC);
    return HEAD + size + KHR_POST_MAC;
}

int khr_post_unseal(uint8_t *data, unsigned int size, uint8_t type, const uint8_t session[8], uint32_t counter, unsigned int plain, const KhrPostKeys *k)
{
    uint8_t mac[32];
    if (!is_head(data, size, type, HEAD + plain + KHR_POST_MAC) || memcmp(data + 8, session, 8) != 0 || get32(data + 16) != counter ||
        get32(data + 20) != 0)
        return 0;
    mac_of(mac, data, HEAD + plain, k);
    if (!khr_same_secret(mac, data + HEAD + plain, KHR_POST_MAC))
        return 0;
    stream(data + HEAD, plain, counter, k);
    return 1;
}

/* --- asking --------------------------------------------------------------------------------------------------------------- */

static int lost(KhrPost *p)
{
    return p->loss && ((p->dice = p->dice * 1103515245u + 12345u) >> 16) % 100 < p->loss;
}

static void say(KhrPost *p)
{
    p->sent = p->tick;
    p->tries++;
    if (!lost(p))
        khr_net_send(p->net, p->server, p->out, p->out_size);
}

static void ask(KhrPost *p, unsigned int size)
{
    p->out_size = size;
    p->tries = 0;
    p->asking = 1;
    say(p);
}

/* Not now: again in ten seconds, twenty, ... five minutes, and not all players at the same moment. */
static void later(KhrPost *p, int trouble)
{
    unsigned int wait = 10u << (p->failures < 5 ? p->failures : 5), chance = 0;
    khr_net_close(p->net);
    p->net = NULL;
    p->asking = 0;
    p->part = 0;
    p->failures++;
    crypto_wipe(p->passing, sizeof p->passing);
    crypto_wipe(p->lasting, sizeof p->lasting);
    crypto_wipe(p->chain, sizeof p->chain);
    if (trouble == KHR_POST_NOT_LET_IN || trouble == KHR_POST_IS_BLOCKED || trouble == KHR_POST_IS_FULL || trouble == KHR_POST_IS_ANOTHER)
        wait = wait < 60 ? 60 : wait; /* (it will hardly be better sooner, and the server counts wrong passwords) */
    if (!khr_net_random(&chance, sizeof chance))
        chance = 0;
    p->trouble = trouble;
    p->state = KHR_POST_WAITING;
    p->due = p->tick + wait * SECOND + chance % (3 * SECOND);
}

static void knock(KhrPost *p)
{
    if (!p->net && !(p->net = khr_net_open_far())) {
        later(p, KHR_POST_NO_NETWORK);
        return;
    }
    if (!khr_net_random(p->nonce, sizeof p->nonce)) {
        later(p, KHR_POST_NO_RANDOM);
        return;
    }
    p->is_another = 0;
    memset(p->out, 0, HELLO_SIZE);
    head(p->out, KHR_POST_HELLO, HELLO_SIZE);
    memcpy(p->out + 8, p->nonce, sizeof p->nonce);
    p->state = KHR_POST_KNOCKING;
    ask(p, HELLO_SIZE);
}

static void start(KhrPost *p)
{
    p->state = KHR_POST_LOOKING_UP;
    p->server.port = khr_net_port(p->port);
    p->server.ip = ipv4(p->host);
    if (p->server.ip)
        knock(p);
    else
        khr_net_lookup(p->host);
}

/* --- a login -------------------------------------------------------------------------------------------------------------- */

/* The order of Noise's IK pattern, as in WireGuard, with the room's key at the start:
 *   first    the room's key, all that was said so far, and what the player's passing key and the server's lasting key come to
 *   second   first, the player's lasting key as it goes over the line (encrypted), and what the two lasting keys come to
 *   session  second, the whole login, the server's passing key, and what that comes to with each of the player's keys */
static void made_of(uint8_t out[32], const uint8_t key[32], const char *label, const void *a, unsigned int a_size, const void *b, unsigned int b_size,
                    const void *c, unsigned int c_size, const void *d, unsigned int d_size)
{
    KhrHmacKey k;
    KhrHmac h;
    khr_hmac_key(&k, key, 32);
    khr_hmac_begin(&h, &k);
    khr_hmac_add(&h, label, (unsigned int)strlen(label));
    khr_hmac_add(&h, a, a_size);
    khr_hmac_add(&h, b, b_size);
    khr_hmac_add(&h, c, c_size);
    khr_hmac_add(&h, d, d_size);
    khr_hmac_end(&h, out);
    crypto_wipe(&k, sizeof k);
    crypto_wipe(&h, sizeof h);
}

void khr_post_first(uint8_t out[32], const uint8_t room[32], const uint8_t *login, const uint8_t salt[16], const uint8_t server[KHR_POST_KEY], const uint8_t shared[32])
{
    KhrSha256 s;
    uint8_t said[32];
    khr_sha256_begin(&s);
    khr_sha256_add(&s, login, 80);
    khr_sha256_add(&s, salt, 16);
    khr_sha256_add(&s, server, KHR_POST_KEY);
    khr_sha256_end(&s, said);
    made_of(out, room, "first", said, 32, shared, 32, "", 0, "", 0);
}

void khr_post_second(uint8_t out[32], const uint8_t first[32], const uint8_t *login, const uint8_t shared[32])
{
    made_of(out, first, "second", login + 80, KHR_POST_KEY, shared, 32, "", 0, "", 0);
}

static void keys_of(KhrPostKeys *k, const uint8_t key[32], char side)
{
    KhrHmacKey session;
    khr_hmac_key(&session, key, 32);
    khr_post_keys(k, &session, side);
    crypto_wipe(&session, sizeof session);
}

void khr_post_session(KhrPostKeys *up, KhrPostKeys *down, const uint8_t second[32], const uint8_t *login, const uint8_t passing[KHR_POST_KEY],
                      const uint8_t shared[32], const uint8_t shared_lasting[32])
{
    KhrSha256 s;
    uint8_t said[32], key[32];
    khr_sha256_begin(&s);
    khr_sha256_add(&s, login, 128);
    khr_sha256_end(&s, said);
    made_of(key, second, "session", said, 32, passing, KHR_POST_KEY, shared, 32, shared_lasting, 32);
    keys_of(up, key, 'c');
    keys_of(down, key, 's');
    crypto_wipe(key, sizeof key);
}

/* X25519; 0 when the other side's key is one of the few that come to nothing whatever the secret. */
static int agree(uint8_t out[32], const uint8_t secret[KHR_POST_KEY], const uint8_t theirs[KHR_POST_KEY])
{
    uint8_t any = 0;
    int i;
    crypto_x25519(out, secret, theirs);
    for (i = 0; i < 32; i++)
        any |= out[i];
    return any != 0;
}

/* The room's key is there: one part a VBlank, then it is sent. */
static void log_in(KhrPost *p)
{
    uint8_t shared[32], key[32], mac[32];
    KhrPostKeys k;
    switch (p->part++) {
    case 0: /* a passing key of this login's own */
        if (!khr_net_random(p->passing, sizeof p->passing)) {
            later(p, KHR_POST_NO_RANDOM);
            return;
        }
        memset(p->out, 0, LOGIN_SIZE);
        head(p->out, KHR_POST_LOGIN, LOGIN_SIZE);
        memcpy(p->out + 8, p->nonce, 16);
        memcpy(p->out + 24, p->stamp, 4);
        memcpy(p->out + 32, p->cookie, 16);
        crypto_x25519_public_key(p->out + 48, p->passing);
        return;
    case 1:
        if (!agree(shared, p->passing, p->heard)) {
            later(p, KHR_POST_NOT_LET_IN);
            return;
        }
        khr_post_first(p->chain, p->room, p->out, p->salt, p->heard, shared);
        crypto_wipe(shared, sizeof shared);
        return;
    case 2: /* the lasting key: another one for each server, so that two of them cannot tell that it is the same player */
        memset(key, 0, sizeof key);
        memcpy(key, p->secret, sizeof p->secret);
        made_of(p->lasting, key, "player", p->heard, KHR_POST_KEY, "", 0, "", 0, "", 0);
        crypto_x25519_public_key(p->out + 80, p->lasting);
        keys_of(&k, p->chain, 'c');
        stream(p->out + 80, KHR_POST_KEY, 0, &k);
        break;
    default:
        if (!agree(shared, p->lasting, p->heard)) {
            later(p, KHR_POST_NOT_LET_IN);
            return;
        }
        khr_post_second(p->chain, p->chain, p->out, shared);
        keys_of(&k, p->chain, 'c');
        mac_of(mac, p->out, 112, &k);
        memcpy(p->out + 112, mac, KHR_POST_MAC);
        /* last, the proof of the password, which the server can look at before all that costs it something */
        made_of(key, p->room, "gate", "", 0, "", 0, "", 0, "", 0);
        made_of(mac, key, "", p->out, 128, "", 0, "", 0, "", 0);
        memcpy(p->out + 128, mac, KHR_POST_MAC);
        p->counter = 0;
        p->part = 0;
        p->state = KHR_POST_LOGGING_IN;
        ask(p, LOGIN_SIZE);
        break;
    }
    crypto_wipe(&k, sizeof k);
    crypto_wipe(shared, sizeof shared);
    crypto_wipe(key, sizeof key);
}

static void post(KhrPost *p)
{
    uint8_t *plain = p->out + HEAD;
    if (p->forget) {
        memset(plain, 0, 16);
        ask(p, khr_post_seal(p->out, KHR_POST_FORGET, p->cookie, ++p->counter, 16, &p->up));
        return;
    }
    memset(plain, 0, KHR_POST_PLAIN);
    memcpy(plain, p->had, 8);
    plain[8] = !p->have_card && due(p, p->next);
    memcpy(plain + 16, p->mine, KHR_AIR_CARD);
    ask(p, khr_post_seal(p->out, KHR_POST_POST, p->cookie, ++p->counter, KHR_POST_PLAIN, &p->up));
}

/* --- hearing -------------------------------------------------------------------------------------------------------------- */

static void answered(KhrPost *p)
{
    p->asking = 0;
    p->due = p->tick + POST_EVERY;
}

static int refused(KhrPost *p, int status)
{
    if (status == KHR_POST_FULL)
        later(p, KHR_POST_IS_FULL);
    else if (status == KHR_POST_BLOCKED)
        later(p, KHR_POST_IS_BLOCKED);
    else
        return 0;
    return 1;
}

static void hear(KhrPost *p, uint8_t *data, unsigned int size)
{
    const uint8_t *plain = data + HEAD;
    switch (p->state) {
    case KHR_POST_KNOCKING:
        if (!is_head(data, size, KHR_POST_CHALLENGE, HELLO_SIZE) || memcmp(data + 8, p->nonce, 16) != 0)
            return;
        if (p->have_known && !khr_same_secret(data + 64, p->known, KHR_POST_KEY)) {
            p->is_another = 1; /* not the server of before: it is told nothing (the right one's answer may still come) */
            return;
        }
        p->asking = 0;
        p->part = 0;
        memcpy(p->heard, data + 64, KHR_POST_KEY);
        memcpy(p->stamp, data + 24, 4);
        memcpy(p->cookie, data + 32, 16);
        memcpy(p->salt, data + 48, 16);
        p->state = KHR_POST_MAKING_KEY;
        if (!p->have_room || memcmp(p->room_salt, p->salt, 16) != 0) {
            uint8_t salt[25];
            memcpy(salt, "khTS room", 9);
            memcpy(salt + 9, p->salt, 16);
            p->have_room = 0;
            khr_pbkdf2_begin(&p->making, p->password, (unsigned int)strlen(p->password), salt, sizeof salt, KHR_POST_ROUNDS);
        }
        return;
    case KHR_POST_LOGGING_IN:
        if (p->part || !is_head(data, size, KHR_POST_WELCOME, WELCOME_SIZE) || memcmp(data + 8, p->cookie, 8) != 0)
            return;
        memcpy(p->welcome, data, WELCOME_SIZE); /* looked at in the next steps */
        p->part = 1;
        return;
    case KHR_POST_ON:
        if (!p->asking)
            return;
        if (p->out[5] == KHR_POST_FORGET) {
            if (!khr_post_unseal(data, size, KHR_POST_DONE, p->cookie, p->counter, 16, &p->down))
                return;
            p->forget = 0;
            p->forgotten = 1;
            p->asking = 0;
            khr_net_close(p->net); /* (the server has closed the session) */
            p->net = NULL;
            p->state = KHR_POST_OFF;
            return;
        }
        if (!khr_post_unseal(data, size, KHR_POST_MAIL, p->cookie, p->counter, KHR_POST_PLAIN, &p->down))
            return;
        answered(p);
        if (refused(p, plain[0]))
            return;
        p->bad_card = plain[0] == KHR_POST_BAD_CARD;
        if (plain[1] && !p->have_card && due(p, p->next)) {
            KhrStation from;
            memcpy(from.id, plain + 16 + 0x5e, 6);
            if (khr_air_card(p->card, plain + 16, &from)) {
                p->have_card = 1;
                p->from = from;
                memcpy(p->tag, plain + 8, 8);
            }
        }
        return;
    default:
        return;
    }
}

/* The server's answer to the login. If it is not the server's, the question goes on. */
static void look_at_welcome(KhrPost *p)
{
    static const uint8_t nothing[15];
    uint8_t shared[32], mac[32], *w = p->welcome;
    int good;
    if (p->part == 1) {
        good = agree(shared, p->passing, w + 24);
        memcpy(p->shared, shared, sizeof shared);
        crypto_wipe(shared, sizeof shared);
        p->part = good ? 2 : 0;
        return;
    }
    p->part = 0;
    good = agree(shared, p->lasting, w + 24);
    khr_post_session(&p->up, &p->down, p->chain, p->out, w + 24, p->shared, shared);
    crypto_wipe(shared, sizeof shared);
    crypto_wipe(p->shared, sizeof p->shared);
    mac_of(mac, w, WELCOME_SIZE - KHR_POST_MAC, &p->down);
    if (!good || get32(w + 16) || get32(w + 20) || !khr_same_secret(mac, w + WELCOME_SIZE - KHR_POST_MAC, KHR_POST_MAC))
        return;
    stream(w + 56, 16, 0, &p->down);
    if (memcmp(w + 57, nothing, sizeof nothing) != 0)
        return;
    if (!p->have_known) {
        memcpy(p->known, p->heard, KHR_POST_KEY);
        p->have_known = p->met = 1;
    }
    if (refused(p, w[56]))
        return;
    crypto_wipe(p->passing, sizeof p->passing);
    crypto_wipe(p->lasting, sizeof p->lasting);
    crypto_wipe(p->chain, sizeof p->chain);
    p->state = KHR_POST_ON;
    p->trouble = KHR_POST_NO_TROUBLE;
    p->failures = 0;
    answered(p);
    p->due = p->tick; /* the first card at once */
}

void khr_post_step(KhrPost *p)
{
    static const unsigned int again[TRIES] = {1 * SECOND, 1 * SECOND, 2 * SECOND, 2 * SECOND, 3 * SECOND, 3 * SECOND};
    int n;
    if (p->state == KHR_POST_OFF)
        return;
    p->tick++;
    for (n = 0; p->asking && n < PACKETS_A_STEP; n++) {
        uint8_t data[KHR_POST_PACKET_MAX + 1]; /* (one more: a longer packet is seen to be longer) */
        KhrNetAddress at;
        const int size = khr_net_receive(p->net, data, sizeof data, &at);
        if (size == 0)
            break;
        if (size < 0) {
            later(p, KHR_POST_NO_NETWORK);
            return;
        }
        if (size <= KHR_POST_PACKET_MAX && at.ip == p->server.ip && at.port == p->server.port && !lost(p))
            hear(p, data, (unsigned int)size);
    }
    switch (p->state) {
    case KHR_POST_WAITING:
        if (due(p, p->due))
            start(p);
        return;
    case KHR_POST_LOOKING_UP: {
        const int found = khr_net_looked_up(&p->server.ip);
        if (found > 0 && usable(p->server.ip))
            knock(p);
        else if (found)
            later(p, KHR_POST_NO_NAME);
        return;
    }
    case KHR_POST_MAKING_KEY:
        if (!p->have_room && khr_pbkdf2_step(&p->making, ROUNDS_A_STEP)) {
            memcpy(p->room, p->making.out, 32);
            memcpy(p->room_salt, p->salt, 16);
            memset(&p->making, 0, sizeof p->making);
            p->have_room = 1;
        }
        else if (p->have_room)
            log_in(p);
        return;
    case KHR_POST_LOGGING_IN:
        if (p->part) {
            look_at_welcome(p);
            return;
        }
        break;
    default:
        break;
    }
    if (p->asking && p->tick - p->sent >= again[p->tries - 1]) {
        if (p->tries < TRIES)
            say(p);
        else
            /* no answer to the password, though there was one to the knock: it is not this room's */
            later(p, p->state == KHR_POST_LOGGING_IN ? KHR_POST_NOT_LET_IN : p->state == KHR_POST_KNOCKING && p->is_another ? KHR_POST_IS_ANOTHER : KHR_POST_NO_ANSWER);
    } else if (p->state == KHR_POST_ON && !p->asking && due(p, p->due) && (p->forget || p->have_mine))
        post(p);
}

/* --- for the game's side -------------------------------------------------------------------------------------------------- */

int khr_post_open(KhrPost *p, const char *address, const char *password, const uint8_t secret[16], const uint8_t *known)
{
    const unsigned int loss = p->loss;
    memset(p, 0, sizeof *p);
    p->loss = loss;
    if (!khr_post_address(address, p->host, &p->port) || !*password || strlen(password) >= sizeof p->password)
        return 0;
    strcpy(p->password, password);
    memcpy(p->secret, secret, sizeof p->secret);
    if (known) {
        memcpy(p->known, known, KHR_POST_KEY);
        p->have_known = 1;
    }
    if (loss && !khr_net_random(&p->dice, sizeof p->dice))
        p->dice = 1;
    start(p);
    return 1;
}

void khr_post_accept(KhrPost *p)
{
    p->have_known = 0;
    p->trouble = KHR_POST_NO_TROUBLE;
    p->failures = 0;
    p->due = p->tick;
}

void khr_post_close(KhrPost *p)
{
    if (p->state == KHR_POST_ON) {
        /* what the game had last, in case the question that said so is still under way */
        memset(p->out + HEAD, 0, 16);
        memcpy(p->out + HEAD, p->had, 8);
        p->out_size = khr_post_seal(p->out, KHR_POST_BYE, p->cookie, ++p->counter, 16, &p->up);
        say(p);
    }
    khr_net_close(p->net);
    p->net = NULL;
    p->asking = 0;
    p->part = 0;
    p->have_card = 0;
    p->state = KHR_POST_OFF;
}

void khr_post_mine(KhrPost *p, const uint8_t card[KHR_AIR_CARD])
{
    /* The station in it is this run's for the local network; the server puts in one of its own making. */
    static const KhrStation somebody = {{2, 0, 0, 0, 0, 1}};
    uint8_t given[KHR_AIR_CARD], clean[KHR_AIR_CARD];
    memcpy(given, card, sizeof given);
    memcpy(given + 0x5e, somebody.id, 6);
    if (!khr_air_card(clean, given, &somebody))
        return;
    memset(clean + 0x5e, 0, 6);
    memcpy(p->mine, clean, sizeof clean);
    p->have_mine = 1;
}

int khr_post_waiting(const KhrPost *p, KhrStation *from, uint8_t card[KHR_AIR_CARD])
{
    if (!p->have_card)
        return 0;
    *from = p->from;
    memcpy(card, p->card, KHR_AIR_CARD);
    return 1;
}

void khr_post_taken(KhrPost *p)
{
    if (!p->have_card)
        return;
    memcpy(p->had, p->tag, 8);
    p->have_card = 0;
    p->next = p->tick + CARD_EVERY;
    if (!p->asking)
        p->due = p->tick; /* the server hears of it at once, so that it does not hand it out again */
}

void khr_post_forget(KhrPost *p)
{
    p->forget = 1;
    p->forgotten = 0;
}
