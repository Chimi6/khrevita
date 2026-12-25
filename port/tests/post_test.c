/* Tag Mode's server from the player's side (runtime/khr_post.c): SHA-256, HMAC, PBKDF2 and X25519 on the published examples, addresses,
 * and a player with a small server of the test's own on a made-up network that loses, delays, doubles and reorders; then
 * whatever bytes one likes. The real server: tools/tests/test_tag_server.py and tools/tagservertest.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/khr_post.h"
#include "../third_party/monocypher.h"

static int failed;
#define CHECK(x) ((x) ? (void)0 : (void)(failed = 1, printf("post_test: line %d: %s\n", __LINE__, #x)))

static unsigned int dice = 1;
static unsigned int roll(unsigned int n)
{
    dice = dice * 1103515245u + 12345u;
    return (dice >> 16 & 0x7fff) % n;
}

/* --- the published examples ------------------------------------------------------------------------------------------------ */

static int is_hex(const uint8_t *got, const char *want)
{
    char text[65];
    int i;
    for (i = 0; i < 32; i++)
        snprintf(text + i * 2, 3, "%02x", got[i]);
    return strcmp(text, want) == 0;
}

static void ciphers(void)
{
    static const struct {
        const char *text, *sum;
    } sums[] = {
        /* FIPS 180-4's examples (NIST) */
        {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
        {"abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu",
         "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"},
    };
    uint8_t out[32], key[131], data[152];
    KhrSha256 s;
    KhrHmacKey k;
    KhrHmac h;
    KhrPbkdf2 p;
    unsigned int i;
    for (i = 0; i < sizeof sums / sizeof sums[0]; i++) {
        khr_sha256_begin(&s);
        khr_sha256_add(&s, sums[i].text, (unsigned int)strlen(sums[i].text));
        khr_sha256_end(&s, out);
        CHECK(is_hex(out, sums[i].sum));
    }
    khr_sha256_begin(&s); /* a million a's, in pieces of every size */
    for (i = 0; i < 1000000;) {
        static const char many[97] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        unsigned int n = i % 97;
        n = n == 0 ? 1 : n > 1000000 - i ? 1000000 - i : n;
        khr_sha256_add(&s, many, n);
        i += n;
    }
    khr_sha256_end(&s, out);
    CHECK(is_hex(out, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    /* RFC 4231, cases 1, 2, 3, 6, 7 */
#define HMAC(key_, key_size, data_, data_size, want)                                                                                    \
    (khr_hmac_key(&k, key_, key_size), khr_hmac_begin(&h, &k), khr_hmac_add(&h, data_, data_size), khr_hmac_end(&h, out), CHECK(is_hex(out, want)))
    memset(key, 0x0b, 20);
    HMAC(key, 20, "Hi There", 8, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    HMAC("Jefe", 4, "what do ya want for nothing?", 28, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    memset(key, 0xaa, 131);
    memset(data, 0xdd, 50);
    HMAC(key, 20, data, 50, "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
    HMAC(key, 131, "Test Using Larger Than Block-Size Key - Hash Key First", 54, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
    HMAC(key, 131,
         "This is a test using a larger than block-size key and a larger than block-size data. The key needs to be hashed before being used by the HMAC algorithm.",
         152, "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2");
    /* RFC 7914, section 11: PBKDF2-HMAC-SHA256's first block, made in slices */
    khr_pbkdf2_begin(&p, "passwd", 6, "salt", 4, 1);
    CHECK(khr_pbkdf2_step(&p, 1) && is_hex(p.out, "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc"));
    khr_pbkdf2_begin(&p, "Password", 8, "NaCl", 4, 80000);
    for (i = 1; !khr_pbkdf2_step(&p, 777); i++)
        ;
    CHECK(i == 103 && is_hex(p.out, "4ddcd8f60b98be21830cee5ef22701f9641a4418d04c0414aeff08876b34ab56"));
    CHECK(khr_same_secret(out, out, 32));
    memcpy(key, out, 32);
    key[31] ^= 1;
    CHECK(!khr_same_secret(out, key, 32) && khr_same_secret(out, key, 31));
}

static void of_hex(uint8_t out[32], const char *text)
{
    unsigned int i, v;
    for (i = 0; i < 32; i++) {
        sscanf(text + i * 2, "%2x", &v);
        out[i] = (uint8_t)v;
    }
}

/* RFC 7748, sections 5.2 and 6.1: what the server's own Python is tried on too */
static void curve(void)
{
    static const char *const examples[][3] = {
        {"a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c",
         "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"},
        {"4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493",
         "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"},
        {"77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f",
         "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742"},
    };
    uint8_t k[32] = {9}, u[32] = {9}, out[32];
    int i;
    for (i = 0; i < 3; i++) {
        of_hex(k, examples[i][0]);
        of_hex(u, examples[i][1]);
        crypto_x25519(out, k, u);
        CHECK(is_hex(out, examples[i][2]));
    }
    crypto_x25519_public_key(out, k);
    CHECK(is_hex(out, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"));
    memset(k, 0, 32), memset(u, 0, 32);
    k[0] = u[0] = 9;
    for (i = 0; i < 1000; i++) {
        crypto_x25519(out, k, u);
        memcpy(u, k, 32);
        memcpy(k, out, 32);
    }
    CHECK(is_hex(k, "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51"));
}

static void addresses(void)
{
    static const struct {
        const char *text, *host;
        int port;
    } good[] = {{"example.org", "example.org", 27260}, {" example.org:1 ", "example.org", 1}, {"10.0.0.2", "10.0.0.2", 27260},
                {"192.168.1.20:65535", "192.168.1.20", 65535}, {"my-home_1.dyn.example", "my-home_1.dyn.example", 27260}, {"nas", "nas", 27260}};
    static const char *const bad[] = {"", " ", ":27260", "a b", "a:", "a:0", "a:65536", "a:123456", "a:12x", "::1", "[::1]:5", "1.2.3", "1.2.3.4.5", "1.2.3.256",
                                      "1..2.3", "0.0.0.0", "255.255.255.255", "224.0.0.1", "0001.2.3.4", "a/b", "a\n", "$(x)", "%s%n", "h\xc3\xa4user.example",
                                      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
    char host[96];
    uint16_t port;
    unsigned int i;
    for (i = 0; i < sizeof good / sizeof good[0]; i++)
        CHECK(khr_post_address(good[i].text, host, &port) && !strcmp(host, good[i].host) && port == good[i].port);
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++)
        if (khr_post_address(bad[i], host, &port))
            failed = 1, printf("post_test: \"%s\" taken for an address\n", bad[i]);
}

/* --- the network: one player's socket and the way to the server and back ---------------------------------------------------- */

#define QUEUE 512
typedef struct {
    uint8_t data[KHR_POST_PACKET_MAX + 1];
    unsigned int size, when;
    KhrNetAddress from;
    int used;
} Packet;
static Packet to_server[QUEUE], to_player[QUEUE];
struct KhrNet {
    int open;
} the_net;
static unsigned int now;
static unsigned int loss, delay, doubled; /* in a hundred; VBlanks at most; in a hundred */
static int no_network, name_state;        /* what a lookup says */
static unsigned long sent_by_player, bytes_by_player;
static const KhrNetAddress server_at = {0x0100000a /* 10.0.0.1 */, 0x7c6a /* 27260 */};

static void put(Packet *queue, KhrNetAddress from, const void *data, unsigned int size)
{
    unsigned int i, copies = roll(100) < doubled ? 2 : 1;
    if (size > sizeof queue[0].data)
        size = sizeof queue[0].data;
    for (i = 0; i < QUEUE && copies; i++)
        if (!queue[i].used) {
            copies--;
            if (roll(100) < loss)
                continue;
            queue[i].used = 1;
            memcpy(queue[i].data, data, size);
            queue[i].size = size;
            queue[i].from = from;
            queue[i].when = now + (delay ? roll(delay + 1) : 0);
        }
}

static int get(Packet *queue, void *data, unsigned int size, KhrNetAddress *from)
{
    int i, first = -1;
    for (i = 0; i < QUEUE; i++)
        if (queue[i].used && queue[i].when <= now && (first < 0 || queue[i].when < queue[first].when))
            first = i;
    if (first < 0)
        return 0;
    if (queue[first].size < size)
        size = queue[first].size;
    memcpy(data, queue[first].data, size);
    *from = queue[first].from;
    queue[first].used = 0;
    return size ? (int)size : KHR_NET_FOREIGN;
}

KhrNet *khr_net_open(uint16_t port)
{
    (void)port;
    return NULL;
}

KhrNet *khr_net_open_far(void)
{
    if (no_network)
        return NULL;
    CHECK(!the_net.open);
    the_net.open = 1;
    memset(to_player, 0, sizeof to_player);
    return &the_net;
}

void khr_net_close(KhrNet *n)
{
    if (n)
        n->open = 0;
}

void khr_net_send(KhrNet *n, KhrNetAddress to, const void *data, unsigned int size)
{
    static const KhrNetAddress player = {0x0200000a, 5};
    CHECK(n->open && to.ip == server_at.ip && to.port == server_at.port);
    sent_by_player++;
    bytes_by_player += size;
    put(to_server, player, data, size);
}

void khr_net_broadcast(KhrNet *n, const void *data, unsigned int size)
{
    (void)n, (void)data, (void)size;
    CHECK(0); /* nothing of the server's side is for everybody */
}

int khr_net_receive(KhrNet *n, void *data, unsigned int size, KhrNetAddress *from)
{
    CHECK(n->open);
    return no_network ? -1 : get(to_player, data, size, from);
}

uint16_t khr_net_port(uint16_t port)
{
    return (uint16_t)(port << 8 | port >> 8);
}

void khr_net_lookup(const char *name)
{
    CHECK(!strcmp(name, "home.example"));
}

int khr_net_looked_up(uint32_t *ip)
{
    *ip = server_at.ip;
    return name_state;
}

static int no_random_after = -1; /* so many more times there are numbers; -1: always */

int khr_net_random(void *out, unsigned int size)
{
    uint8_t *p = out;
    if (no_random_after == 0)
        return 0;
    if (no_random_after > 0)
        no_random_after--;
    while (size--)
        *p++ = (uint8_t)roll(256);
    return 1;
}

/* --- the test's server: one player's session, cards made up by number --------------------------------------------------------- */

static struct {
    int up, status, cards, given; /* cards: so many there are to hand out; given: the player says it had them */
    char password[64];
    uint8_t salt[16], cookie[16], nonce[16], stamp[4], room[32], secret[32], lasting[32], who[32], last[KHR_POST_PACKET_MAX], reply[KHR_POST_PACKET_MAX];
    unsigned int reply_size, last_size;
    int in, posts, forgets, byes, logins, wrong;
    uint32_t counter;
    KhrPostKeys c, s;
    uint8_t mine[KHR_AIR_CARD];
} server;

static void make_card(uint8_t *c, int i)
{
    memset(c, 0, KHR_AIR_CARD);
    c[0] = (uint8_t)i;
    c[0x10] = (uint8_t)('A' + i % 26);
    c[0x26] = '!';
    c[0x5e] = 2, c[0x63] = (uint8_t)(i + 1);
    c[0x65] = 10, c[0x67] = 31, c[0x68] = 5, c[0x6b] = 9;
}

static void server_start(const char *password)
{
    KhrPbkdf2 p;
    uint8_t salt[25] = "khTS room";
    memset(&server, 0, sizeof server);
    server.up = 1;
    strcpy(server.password, password);
    khr_net_random(server.salt, 16);
    memcpy(salt + 9, server.salt, 16);
    khr_pbkdf2_begin(&p, password, (unsigned int)strlen(password), salt, 25, KHR_POST_ROUNDS);
    khr_pbkdf2_step(&p, KHR_POST_ROUNDS);
    memcpy(server.room, p.out, 32);
    khr_net_random(server.secret, 32);
    crypto_x25519_public_key(server.lasting, server.secret);
}

/* HMAC with a label's worth of key work around it, as the packets have it */
static void hmac(uint8_t out[32], const uint8_t *key, const void *data, unsigned int size)
{
    KhrHmacKey k;
    KhrHmac h;
    khr_hmac_key(&k, key, 32);
    khr_hmac_begin(&h, &k);
    khr_hmac_add(&h, data, size);
    khr_hmac_end(&h, out);
}

static void crypt(uint8_t *data, unsigned int size, const KhrPostKeys *k) /* the counter is 0, one block at most */
{
    static const uint8_t at[8];
    uint8_t block[32];
    KhrHmac h;
    unsigned int i;
    khr_hmac_begin(&h, &k->stream);
    khr_hmac_add(&h, at, 8);
    khr_hmac_end(&h, block);
    for (i = 0; i < size; i++)
        data[i] ^= block[i];
}

static void sign(uint8_t out[32], const uint8_t *data, unsigned int size, const KhrPostKeys *k)
{
    KhrHmac h;
    khr_hmac_begin(&h, &k->mac);
    khr_hmac_add(&h, data, size);
    khr_hmac_end(&h, out);
}

static void server_reply(const uint8_t *data, unsigned int size, KhrNetAddress to)
{
    (void)to;
    put(to_player, server_at, data, size);
}

static void server_hears(uint8_t *d, unsigned int size, KhrNetAddress from)
{
    uint8_t out[KHR_POST_PACKET_MAX] = {0};
    if (d[5] == KHR_POST_HELLO && size == KHR_POST_HELLO_SIZE) {
        memcpy(out, d, 24);
        out[5] = KHR_POST_CHALLENGE;
        if (memcmp(server.nonce, d + 8, 16) != 0) { /* (the same knock again gets the same cookie: the real one works it out) */
            memcpy(server.nonce, d + 8, 16);
            khr_net_random(server.stamp, 4);
            khr_net_random(server.cookie, 16);
            server.in = 0;
        }
        memcpy(out + 24, server.stamp, 4);
        memcpy(out + 32, server.cookie, 16);
        memcpy(out + 48, server.salt, 16);
        memcpy(out + 64, server.lasting, 32);
        server_reply(out, KHR_POST_HELLO_SIZE, from);
    } else if (d[5] == KHR_POST_LOGIN && size == KHR_POST_LOGIN_SIZE && memcmp(d + 32, server.cookie, 16) == 0) {
        KhrHmacKey k;
        KhrPostKeys c, unused;
        uint8_t key[32], mac[32], shared[32], both[32], passing[32], sent[32];
        if (server.in) {
            if (!server.counter)
                server_reply(server.reply, server.reply_size, from);
            return;
        }
        hmac(key, server.room, "gate", 4);
        hmac(mac, key, d, 128);
        if (memcmp(mac, d + 128, 16) != 0) {
            server.wrong++;
            return;
        }
        crypto_x25519(shared, server.secret, d + 48);
        khr_post_first(key, server.room, d, server.salt, server.lasting, shared);
        memcpy(sent, d + 80, 32);
        khr_hmac_key(&k, key, 32);
        khr_post_keys(&c, &k, 'c');
        crypt(sent, 32, &c);
        crypto_x25519(shared, server.secret, sent);
        khr_post_second(key, key, d, shared);
        khr_hmac_key(&k, key, 32);
        khr_post_keys(&c, &k, 'c');
        sign(mac, d, 112, &c);
        CHECK(memcmp(mac, d + 112, 16) == 0);
        CHECK(!server.logins || memcmp(server.who, sent, 32) == 0); /* the same player each time */
        memcpy(server.who, sent, 32);
        khr_net_random(passing, 32);
        memcpy(out, "KhTS\2", 5);
        out[5] = KHR_POST_WELCOME;
        out[6] = KHR_POST_WELCOME_SIZE;
        memcpy(out + 8, server.cookie, 8);
        crypto_x25519_public_key(out + 24, passing);
        crypto_x25519(shared, passing, d + 48);
        crypto_x25519(both, passing, sent);
        khr_post_session(&server.c, &server.s, key, d, out + 24, shared, both);
        khr_post_session(&unused, &c, key, d, out + 24, shared, both);
        CHECK(memcmp(&c, &server.s, sizeof c) == 0);
        server.logins++;
        server.in = server.status == KHR_POST_OK;
        server.counter = 0;
        out[56] = (uint8_t)server.status;
        crypt(out + 56, 16, &server.s);
        sign(mac, out, 72, &server.s);
        memcpy(out + 72, mac, 16);
        server.reply_size = KHR_POST_WELCOME_SIZE;
        memcpy(server.reply, out, server.reply_size);
        server_reply(out, server.reply_size, from);
    } else if (server.in && size > 40) {
        const uint32_t counter = d[16] | (uint32_t)d[17] << 8;
        const uint8_t type = d[5];
        const unsigned int plain = type == KHR_POST_POST ? KHR_POST_PLAIN : 16;
        if (server.last_size == size && memcmp(d, server.last, size) == 0) {
            if (server.reply_size)
                server_reply(server.reply, server.reply_size, from);
            return;
        }
        if (counter <= server.counter)
            return;
        memcpy(server.last, d, size);
        if (!khr_post_unseal(d, size, type, server.cookie, counter, plain, &server.c)) {
            CHECK(0);
            return;
        }
        server.last_size = size;
        server.counter = counter;
        server.reply_size = 0;
        if (type == KHR_POST_BYE)
            server.byes++;
        if (type == KHR_POST_FORGET) {
            server.forgets++;
            server.reply_size = khr_post_seal(out, KHR_POST_DONE, server.cookie, counter, 16, &server.s);
        }
        if (type != KHR_POST_FORGET && d[24])
            server.given = server.given > d[24] ? server.given : d[24];
        if (type == KHR_POST_POST) {
            server.posts++;
            memcpy(server.mine, d + 40, KHR_AIR_CARD);
            if (d[32] && server.given < server.cards) {
                out[25] = 1;
                out[32] = (uint8_t)(server.given + 1);
                make_card(out + 40, server.given);
            }
            server.reply_size = khr_post_seal(out, KHR_POST_MAIL, server.cookie, counter, KHR_POST_PLAIN, &server.s);
        }
        if (server.reply_size) {
            memcpy(server.reply, out, server.reply_size);
            server_reply(out, server.reply_size, from);
        }
    }
}

static KhrPost player;
static const uint8_t *known; /* the server's key, from an earlier time */
static int got[256], taken;

static void begin(const char *password)
{
    static const uint8_t secret[16] = "0123456789abcde";
    uint8_t mine[KHR_AIR_CARD];
    memset(to_server, 0, sizeof to_server);
    memset(got, 0, sizeof got);
    taken = 0;
    CHECK(khr_post_open(&player, "home.example", password, secret, known));
    make_card(mine, 77);
    khr_post_mine(&player, mine);
}

static void moment(void)
{
    uint8_t data[KHR_POST_PACKET_MAX + 1], card[KHR_AIR_CARD], want[KHR_AIR_CARD];
    KhrNetAddress from;
    KhrStation who;
    int size;
    now++;
    khr_post_step(&player);
    while ((size = get(to_server, data, sizeof data, &from)) != 0)
        if (server.up)
            server_hears(data, (unsigned int)size, from);
    if (khr_post_waiting(&player, &who, card) && roll(200) == 0) {
        make_card(want, card[0]);
        CHECK(memcmp(want, card, sizeof card) == 0 && who.id[5] == card[0] + 1);
        got[card[0]]++;
        taken++;
        khr_post_taken(&player);
    }
}

static unsigned int until(int (*done)(void), unsigned int most)
{
    unsigned int n;
    for (n = 0; n < most && !done(); n++)
        moment();
    CHECK(n < most);
    return n;
}

static int all_there(void) { return server.cards > 0 && server.given == server.cards; }
static int is_on(void) { return player.state == KHR_POST_ON; }
static int in_trouble(void) { return player.trouble != KHR_POST_NO_TROUBLE; }
static int is_off(void) { return player.state == KHR_POST_OFF; }

static void meetings(void)
{
    static const struct {
        unsigned int loss, delay, doubled;
    } with[] = {{0, 0, 0}, {20, 30, 10}, {0, 100, 50}, {50, 20, 0}};
    unsigned int k, seed, i;
    name_state = 1;
    for (k = 0; k < sizeof with / sizeof with[0]; k++) {
        unsigned long sum = 0;
        for (seed = 1; seed <= 6; seed++) {
            uint8_t mine[KHR_AIR_CARD];
            dice = seed;
            server_start("correct horse");
            server.cards = 5;
            loss = with[k].loss, delay = with[k].delay, doubled = with[k].doubled;
            begin("correct horse");
            sum += until(all_there, 400000);
            for (i = 0; i < 5; i++)
                CHECK(got[i] == 1); /* each once, however often it was said */
            CHECK(taken == 5);
            make_card(mine, 77);
            memset(mine + 0x5e, 0, 6); /* the station is nobody's business */
            CHECK(memcmp(mine, server.mine, sizeof mine) == 0);
            khr_post_close(&player);
            CHECK(!the_net.open && player.state == KHR_POST_OFF);
        }
        printf("post_test: %u %% lost, %u VBlanks late, %u %% twice: five cards after %.0f s on average\n", loss, delay, doubled, sum / 6.0 / 60);
    }
    loss = delay = doubled = 0;
}

static void troubles(void)
{
    static const uint8_t secret[16];
    uint8_t kept[2][32];
    unsigned int n;
    dice = 5;
    CHECK(!khr_post_open(&player, "home.example", "", secret, NULL) && !khr_post_open(&player, "a b", "password", secret, NULL));
    khr_post_step(&player);
    khr_post_close(&player);

    server_start("correct horse"); /* a wrong password: said so, no login, no storm of tries */
    begin("wrong horse");
    until(in_trouble, 5000);
    CHECK(player.trouble == KHR_POST_NOT_LET_IN && !server.logins && !server.in);
    sent_by_player = 0;
    for (n = 0; n < 60 * 3600; n++)
        moment();
    CHECK(sent_by_player < 200 && !server.logins);
    khr_post_close(&player);

    begin("correct horse"); /* the server goes, and comes back with other keys */
    until(is_on, 5000);
    server.up = 0;
    until(in_trouble, 5000);
    CHECK(player.trouble == KHR_POST_NO_ANSWER && !the_net.open);
    sent_by_player = 0;
    for (n = 0; n < 60 * 3600; n++)
        moment();
    CHECK(sent_by_player < 200);
    memcpy(kept[0], server.secret, 32), memcpy(kept[1], server.lasting, 32);
    server_start("correct horse"); /* (another salt; its lasting key it has kept) */
    memcpy(server.secret, kept[0], 32), memcpy(server.lasting, kept[1], 32);
    server.cards = 1;
    until(all_there, 60 * 400);
    CHECK(player.trouble == KHR_POST_NO_TROUBLE);
    no_network = 1; /* the network goes, and comes back */
    until(in_trouble, 5000);
    CHECK(player.trouble == KHR_POST_NO_NETWORK);
    no_network = 0;
    server.cards = 2;
    until(all_there, 60 * 400);
    khr_post_close(&player);
    moment();

    name_state = -1; /* no such name; then a name that takes its time */
    begin("correct horse");
    until(in_trouble, 10);
    CHECK(player.trouble == KHR_POST_NO_NAME);
    name_state = 0;
    for (n = 0; n < 10000; n++)
        moment();
    CHECK(player.state == KHR_POST_LOOKING_UP);
    name_state = 1;
    until(is_on, 5000);
    khr_post_close(&player);

    server.status = KHR_POST_FULL;
    begin("correct horse");
    until(in_trouble, 5000);
    CHECK(player.trouble == KHR_POST_IS_FULL && !the_net.open);
    khr_post_close(&player);
    server.status = KHR_POST_BLOCKED;
    begin("correct horse");
    until(in_trouble, 5000);
    CHECK(player.trouble == KHR_POST_IS_BLOCKED);
    khr_post_close(&player);

    server.status = KHR_POST_OK; /* the card deleted, on a bad line */
    loss = 30;
    begin("correct horse");
    khr_post_forget(&player);
    until(is_off, 60 * 600);
    CHECK(player.forgotten && server.forgets == 1 && !the_net.open);
    loss = 0;
}

/* The server's lasting key: remembered from the first meeting, and nobody else is told anything. */
static void another_server(void)
{
    static uint8_t first[32];
    int logins, n;
    dice = 6;
    server_start("correct horse");
    begin("correct horse");
    until(is_on, 5000);
    CHECK(player.met && player.have_known && !memcmp(player.known, server.lasting, 32));
    memcpy(first, server.lasting, 32);
    khr_post_close(&player);

    known = first; /* again, and it is the same */
    begin("correct horse");
    until(is_on, 5000);
    CHECK(!player.met);
    khr_post_close(&player);

    server_start("correct horse"); /* somebody else who has even the password */
    begin("correct horse");
    until(in_trouble, 5000);
    CHECK(player.trouble == KHR_POST_IS_ANOTHER && !player.met && !the_net.open);
    for (n = 0; n < 60 * 3600; n++)
        moment();
    CHECK(!server.logins && !server.wrong && player.trouble == KHR_POST_IS_ANOTHER); /* no login ever went out to it */

    khr_post_accept(&player); /* the player says it is right */
    until(is_on, 60 * 30);
    CHECK(player.met && !memcmp(player.known, server.lasting, 32) && player.trouble == KHR_POST_NO_TROUBLE);
    khr_post_close(&player);
    known = NULL;

    memset(server.lasting, 0, 32); /* a "key" with which every secret comes to the same */
    logins = server.logins;
    begin("correct horse");
    until(in_trouble, 5000);
    CHECK(player.trouble == KHR_POST_NOT_LET_IN && server.logins == logins && !server.wrong && !player.met);
    khr_post_close(&player);
}

/* The system has no numbers that nobody can guess: no packet goes out that needs one. */
static void no_numbers(void)
{
    int n;
    dice = 7;
    server_start("correct horse");
    for (n = 0; n < 2; n++) { /* none for the knock; none for the login's passing key */
        sent_by_player = 0;
        no_random_after = n;
        begin("correct horse");
        until(in_trouble, 5000);
        CHECK(player.trouble == KHR_POST_NO_RANDOM && sent_by_player == (unsigned int)n && !the_net.open && !server.logins && !server.wrong);
        no_random_after = 0;
        until(in_trouble, 5000);
        no_random_after = -1; /* and when they are back */
        until(is_on, 60 * 60);
        khr_post_close(&player);
        moment();
        server.logins = 0;
    }
}

/* A server that wants to flood the player with letters: no more than one in 45 seconds comes through. */
static void pace(void)
{
    unsigned int n;
    dice = 8;
    server_start("correct horse");
    server.cards = 200;
    begin("correct horse");
    for (n = 0; n < 60 * 60 * 30; n++)
        moment();
    CHECK(taken >= 30 && taken <= 41);
    khr_post_close(&player);
    moment();
    CHECK(server.byes == 1);
}

/* Bytes at random, the server's own packets changed, cut, old, or from elsewhere, all through a session: nothing but the
 * server's own cards gets in (moment looks at each), and the session goes on. */
static void hostile(void)
{
    static uint8_t old[32][KHR_POST_PACKET_MAX + 1];
    static unsigned int old_size[32];
    const KhrNetAddress evil = {0x0300000a, server_at.port}, other_port = {server_at.ip, 9};
    unsigned long n, thrown = 0;
    dice = 99;
    server_start("correct horse");
    server.cards = 60;
    begin("correct horse");
    for (n = 0; n < 200000; n++) {
        int i, k;
        for (i = 0; i < QUEUE; i++) /* what the server says is kept, to be said again */
            if (to_player[i].used && to_player[i].from.ip == server_at.ip && to_player[i].when > now - 1 && roll(4) == 0) {
                k = (int)roll(32);
                memcpy(old[k], to_player[i].data, to_player[i].size);
                old_size[k] = to_player[i].size;
            }
        for (i = 0; i < 10; i++) {
            uint8_t b[KHR_POST_PACKET_MAX + 1];
            unsigned int size = roll(sizeof b + 1), j;
            k = (int)roll(32);
            if (roll(3) == 0 || !old_size[k]) {
                for (j = 0; j < size; j++)
                    b[j] = (uint8_t)roll(256);
                if (roll(2) && size >= 8) {
                    memcpy(b, "KhTS\2", 5);
                    b[5] = (uint8_t)roll(KHR_POST_TYPES + 1);
                    b[6] = (uint8_t)size, b[7] = 0;
                }
            } else {
                size = old_size[k];
                memcpy(b, old[k], size);
                for (j = roll(4); j; j--)
                    b[roll(8) ? roll(size) : roll(24)] ^= (uint8_t)(1u << roll(8));
                if (roll(8) == 0)
                    size = roll(size + 1);
            }
            put(to_player, roll(4) ? server_at : roll(2) ? evil : other_port, b, size);
            thrown++;
        }
        moment();
    }
    CHECK(server.given >= 55 && player.trouble == KHR_POST_NO_TROUBLE);
    printf("post_test: %lu hostile packets: %d cards, all the server's; %d logins\n", thrown, taken, server.logins);
    khr_post_close(&player);

    /* The right key and any card at all (a server that lies): only what khr_air_card takes. */
    {
        KhrHmacKey session;
        KhrPostKeys keys;
        uint8_t key[32] = {1}, name[8] = {2};
        long good = 0;
        khr_hmac_key(&session, key, 32);
        khr_post_keys(&keys, &session, 's');
        memset(&player, 0, sizeof player);
        for (n = 0; n < 200000; n++) {
            uint8_t b[KHR_POST_PACKET_MAX], card[KHR_AIR_CARD];
            KhrStation who;
            unsigned int size, k;
            player.state = KHR_POST_ON;
            player.net = khr_net_open_far();
            player.server = server_at;
            player.asking = 1, player.tries = 1, player.sent = player.tick;
            player.counter = (uint32_t)n + 1;
            player.have_card = 0;
            player.down = keys;
            memcpy(player.cookie, name, 8);
            player.out[5] = KHR_POST_POST;
            memset(b, 0, sizeof b);
            b[25] = 1;
            make_card(b + 40, (int)roll(20));
            for (k = roll(6); k; k--)
                b[24 + roll(KHR_POST_PLAIN)] = (uint8_t)roll(256);
            size = khr_post_seal(b, KHR_POST_MAIL, name, (uint32_t)n + 1, KHR_POST_PLAIN, &keys);
            put(to_player, server_at, b, size);
            now++;
            khr_post_step(&player);
            if (khr_post_waiting(&player, &who, card)) {
                uint8_t again[KHR_AIR_CARD];
                CHECK(khr_air_card(again, card, &who) && !memcmp(again, card, sizeof card));
                good++;
            }
            khr_net_close(player.net);
        }
        CHECK(good > 1000);
        player.state = KHR_POST_OFF;
    }
}

int main(void)
{
    ciphers();
    curve();
    addresses();
    meetings();
    troubles();
    another_server();
    no_numbers();
    pace();
    hostile();
    printf("post_test: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
