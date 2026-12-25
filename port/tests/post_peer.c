/* Players for the real server (server/khrevita_tag_server.py), as many as asked for, over the real network code: what the game
 * does with khr_post.c, without the game. tools/tagservertest.py starts it and reads what it prints.
 *
 *     post_peer <address> <password> <first number> <players> <seconds> <VBlanks a second> [forget]
 *
 * Player n has a secret, a name and an avatar made from n. Lines: "<n> state <state> <trouble>", "<n> met <the other's n>
 * <station>", "<n> forgotten", "<n> key <the server's lasting key>" at a first meeting; $POST_PEER_KNOWN is that key from an earlier time. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../runtime/khr_post.h"

#define MOST 64
static KhrPost post[MOST];

static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    const int first = argc > 6 ? atoi(argv[3]) : 0, players = argc > 6 ? atoi(argv[4]) : 0;
    const double length = argc > 6 ? atof(argv[5]) : 0, rate = argc > 6 ? atof(argv[6]) : 0, start = seconds();
    static int state[MOST], trouble[MOST];
    static unsigned int since[MOST];
    double steps = 0;
    const char *server = getenv("POST_PEER_KNOWN");
    uint8_t known[KHR_POST_KEY] = {0};
    int i;
    for (i = 0; server && i < KHR_POST_KEY && server[i * 2] && server[i * 2 + 1]; i++) {
        unsigned int v = 0;
        sscanf(server + i * 2, "%2x", &v);
        known[i] = (uint8_t)v;
    }
    if (players < 1 || players > MOST || rate < 1) {
        fprintf(stderr, "usage: post_peer <address> <password> <first number> <players> <seconds> <VBlanks a second> [forget]\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (i = 0; i < players; i++) {
        uint8_t secret[16] = "a test's player", card[KHR_AIR_CARD] = {0};
        const int n = first + i;
        secret[15] = (uint8_t)n;
        card[0] = (uint8_t)(n & 15);
        card[0x10] = 'N', card[0x12] = (uint8_t)('0' + n / 100), card[0x14] = (uint8_t)('0' + n / 10 % 10), card[0x16] = (uint8_t)('0' + n % 10);
        card[0x26] = '!';
        if (!khr_post_open(&post[i], argv[1], argv[2], secret, server ? known : NULL)) {
            fprintf(stderr, "post_peer: not an address or a password\n");
            return 2;
        }
        khr_post_mine(&post[i], card);
        if (argc > 7)
            khr_post_forget(&post[i]);
        state[i] = -1;
    }
    while (seconds() - start < length) {
        for (; steps < (seconds() - start) * rate; steps++)
            for (i = 0; i < players; i++) {
                KhrPost *p = &post[i];
                uint8_t card[KHR_AIR_CARD];
                KhrStation from;
                khr_post_step(p);
                if ((int)p->state != state[i] || (int)p->trouble != trouble[i])
                    printf("%d state %d %d\n", first + i, state[i] = (int)p->state, trouble[i] = (int)p->trouble);
                if (p->met) {
                    int k;
                    printf("%d key ", first + i);
                    for (k = 0; k < KHR_POST_KEY; k++)
                        printf("%02x", p->known[k]);
                    printf("\n");
                    p->met = 0;
                }
                if (p->forgotten) {
                    printf("%d forgotten\n", first + i);
                    p->forgotten = 0;
                }
                if (!khr_post_waiting(p, &from, card))
                    since[i] = 0;
                else if (++since[i] > 60) { /* (the game takes a while to scan) */
                    printf("%d met %d %02x%02x%02x%02x%02x%02x\n", first + i, (card[0x12] - '0') * 100 + (card[0x14] - '0') * 10 + card[0x16] - '0',
                           from.id[0], from.id[1], from.id[2], from.id[3], from.id[4], from.id[5]);
                    khr_post_taken(p);
                }
            }
        nanosleep(&(struct timespec){0, 2000000}, NULL);
    }
    for (i = 0; i < players; i++)
        khr_post_close(&post[i]);
    return 0;
}
