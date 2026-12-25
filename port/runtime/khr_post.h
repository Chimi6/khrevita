/* Tag Mode's server from the player's side (docs/port/avatar_sector.md "Over the internet"): it keeps each player's latest
 * card and hands out the others'. The server is server/khrevita_tag_server.py. No game in here: khr_online.c joins this to
 * the settings and the wireless manager, port/tests/post_test.c tries it alone. Our own code. */
#ifndef KHR_POST_H
#define KHR_POST_H

#include <stdint.h>

#include "khr_air.h"
#include "khr_sha256.h"

#define KHR_POST_PORT 27260 /* UDP, unless the address names another */
#define KHR_POST_ROUNDS 20000 /* PBKDF2's, for the room's password */
#define KHR_POST_NONCE 16
#define KHR_POST_MAC 16
#define KHR_POST_PLAIN 144 /* the most a sealed packet carries */
#define KHR_POST_KEY 32 /* a lasting or a passing key, X25519's */
#define KHR_POST_HELLO_SIZE 96
#define KHR_POST_LOGIN_SIZE 144
#define KHR_POST_WELCOME_SIZE 88
#define KHR_POST_PACKET_MAX (24 + KHR_POST_PLAIN + KHR_POST_MAC)

enum { KHR_POST_HELLO = 1, KHR_POST_CHALLENGE, KHR_POST_LOGIN, KHR_POST_WELCOME, KHR_POST_POST, KHR_POST_MAIL, KHR_POST_FORGET,
       KHR_POST_DONE, KHR_POST_BYE, KHR_POST_TYPES };
enum { KHR_POST_OK = 0, KHR_POST_FULL, KHR_POST_BLOCKED, KHR_POST_BAD_CARD }; /* what the server says */

typedef struct {
    KhrHmacKey mac, stream;
} KhrPostKeys; /* one direction's */

typedef struct {
    enum { KHR_POST_OFF, KHR_POST_WAITING, KHR_POST_LOOKING_UP, KHR_POST_KNOCKING, KHR_POST_MAKING_KEY, KHR_POST_LOGGING_IN, KHR_POST_ON } state;
    /* why it is not ON: shown to the player */
    enum { KHR_POST_NO_TROUBLE, KHR_POST_NO_NETWORK, KHR_POST_NO_NAME, KHR_POST_NO_ANSWER, KHR_POST_NOT_LET_IN, KHR_POST_IS_FULL, KHR_POST_IS_BLOCKED,
           KHR_POST_IS_ANOTHER, KHR_POST_NO_RANDOM } trouble;
    char host[96], password[96];
    uint16_t port;
    uint8_t secret[16];
    KhrNet *net;
    KhrNetAddress server;
    unsigned int tick, due, failures;
    /* the one request under way */
    uint8_t out[KHR_POST_PACKET_MAX];
    unsigned int out_size, tries, sent;
    int asking;
    /* the session */
    uint8_t nonce[KHR_POST_NONCE], stamp[4], cookie[KHR_POST_NONCE], salt[KHR_POST_NONCE];
    int have_room;
    uint8_t room_salt[KHR_POST_NONCE], room[32]; /* the password's key, for that salt */
    KhrPbkdf2 making;
    /* the server's lasting key: `known` as it was the first time (have_known), `heard` as it says now; `met`: it has just proved a new one,
     * to be remembered */
    int have_known, met, is_another;
    uint8_t known[KHR_POST_KEY], heard[KHR_POST_KEY];
    int part; /* of a login's work: one costly step a VBlank */
    uint8_t passing[KHR_POST_KEY], lasting[KHR_POST_KEY], chain[32], shared[32], welcome[KHR_POST_WELCOME_SIZE]; /* secrets, and the answer being looked at */
    KhrPostKeys up, down;
    uint32_t counter;
    /* cards */
    int have_mine, forget, forgotten, bad_card;
    uint8_t mine[KHR_AIR_CARD];
    int have_card;
    uint8_t card[KHR_AIR_CARD], tag[8], had[8];
    KhrStation from;
    unsigned int next; /* no card is asked for before this tick */
    unsigned int loss, dice; /* a test's: so many in a hundred packets are lost, either way */
} KhrPost;

/* "name", "1.2.3.4", either with ":port": 0 when it is none of these. */
int khr_post_address(const char *text, char host[96], uint16_t *port);
/* Starts with these settings; `secret` is what only this player has, `known` the server's lasting key from an earlier time or NULL. 0 when the address or the password cannot be right.
 * Nothing here waits: khr_post_step does it all, a little at a time. */
int khr_post_open(KhrPost *p, const char *address, const char *password, const uint8_t secret[16], const uint8_t *known);
void khr_post_close(KhrPost *p); /* says goodbye */
void khr_post_accept(KhrPost *p); /* another lasting key is all right: the next one counts */
void khr_post_step(KhrPost *p);  /* once a VBlank */
void khr_post_mine(KhrPost *p, const uint8_t card[KHR_AIR_CARD]); /* the player's own card, as it is now */
/* Somebody's card is here, looked over: whose, and its bytes. It stays until khr_post_taken says that the game has had it. */
int khr_post_waiting(const KhrPost *p, KhrStation *from, uint8_t card[KHR_AIR_CARD]);
void khr_post_taken(KhrPost *p);
/* Has the server delete this player's card instead of leaving one; `forgotten` once it has. */
void khr_post_forget(KhrPost *p);

/* The keys of a login, each from the one before and one thing more (khr_post.c "a login"). `login` is the packet as it goes out. */
void khr_post_first(uint8_t out[32], const uint8_t room[32], const uint8_t *login, const uint8_t salt[16], const uint8_t server[KHR_POST_KEY], const uint8_t shared[32]);
void khr_post_second(uint8_t out[32], const uint8_t first[32], const uint8_t *login, const uint8_t shared[32]);
void khr_post_session(KhrPostKeys *up, KhrPostKeys *down, const uint8_t second[32], const uint8_t *login, const uint8_t passing[KHR_POST_KEY],
                      const uint8_t shared[32], const uint8_t shared_lasting[32]);
/* The packets, for the tests as well: seals out[24..24+size) in place behind its head and returns the whole size; opens one,
 * 0 when it is not what the key's owner sent. */
void khr_post_keys(KhrPostKeys *k, const KhrHmacKey *session, char side);
unsigned int khr_post_seal(uint8_t *out, uint8_t type, const uint8_t session[8], uint32_t counter, unsigned int size, const KhrPostKeys *k);
int khr_post_unseal(uint8_t *data, unsigned int size, uint8_t type, const uint8_t session[8], uint32_t counter, unsigned int plain, const KhrPostKeys *k);

#endif
