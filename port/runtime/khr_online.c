/* Tag Mode over a server somebody runs (khr_online.h; docs/port/avatar_sector.md "Over the internet"). Settings: tag_online
 * (off), tag_server (name or IPv4 address, with :port or not), tag_password (the room's); tag_key is made here once and is
 * how the server knows this player again, tag_known1.. are the servers' own keys as they were at the first meeting, tag_forget
 * stands while the server has still to delete the card. */
#include "khr_online.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_post.h"
#include "khr_runtime.h"

#define KNOWN 8 /* servers remembered, the latest first */

static KhrPost line;
static int is_open;

int khr_online_forgetting(void)
{
    return khr_setting_int("tag_forget", 0) != 0;
}

static int settled(void)
{
    static char host[96];
    uint16_t port;
    return khr_post_address(khr_setting("tag_server", ""), host, &port) && *khr_setting("tag_password", "");
}

int khr_online_on(void)
{
    return khr_setting_int("tag_online", 0) != 0 && settled();
}

int khr_online_open_now(void)
{
    return is_open;
}

/* 16 bytes only this copy has: whoever has them is this player to the server. Not the console's number, nor made from it. */
static int player_key(uint8_t key[16])
{
    static char text[33];
    const char *kept = khr_setting("tag_key", "");
    unsigned int i, v;
    if (strlen(kept) == 32 && strspn(kept, "0123456789abcdef") == 32 && strspn(kept, "0") < 32) {
        for (i = 0; i < 16; i++) {
            sscanf(kept + i * 2, "%2x", &v);
            key[i] = (uint8_t)v;
        }
        return 1;
    }
    if (!khr_net_random(key, 16))
        return 0;
    for (i = 0; i < 16; i++)
        snprintf(text + i * 2, 3, "%02x", key[i]);
    khr_setting_set("tag_key", text);
    return 1;
}

/* --- the servers' keys: "tag_known1=<16 digits for the address> <the key's 64>" ------------------------------------------------- */

static void digits(char *out, const uint8_t *bytes, int n)
{
    int i;
    for (i = 0; i < n; i++)
        snprintf(out + i * 2, 3, "%02x", bytes[i]);
}

/* what stands for "host:port" in the settings (a name can be longer than a setting) */
static void address_mark(char out[17], const char *host, uint16_t port)
{
    KhrSha256 s;
    uint8_t sum[32];
    char text[104];
    int i, n = snprintf(text, sizeof text, "%s:%u", host, port);
    for (i = 0; i < n; i++)
        if (text[i] >= 'A' && text[i] <= 'Z')
            text[i] = (char)(text[i] + 'a' - 'A');
    khr_sha256_begin(&s);
    khr_sha256_add(&s, text, (unsigned int)n);
    khr_sha256_end(&s, sum);
    digits(out, sum, 8);
}

static const char *known_name(int i)
{
    static char name[24];
    snprintf(name, sizeof name, "tag_known%d", i + 1);
    return name;
}

static int find_known(const char mark[17])
{
    int i;
    for (i = 0; i < KNOWN; i++)
        if (strncmp(khr_setting(known_name(i), ""), mark, 16) == 0)
            return i;
    return -1;
}

static int known_key(uint8_t key[KHR_POST_KEY])
{
    static char host[96];
    char mark[17];
    const char *kept;
    uint16_t port;
    unsigned int v;
    int i;
    if (!khr_post_address(khr_setting("tag_server", ""), host, &port))
        return 0;
    address_mark(mark, host, port);
    if ((i = find_known(mark)) < 0)
        return 0;
    kept = khr_setting(known_name(i), "") + 16;
    memset(key, 0, KHR_POST_KEY);
    if (*kept == ' ' && strlen(kept) == 65 && strspn(kept + 1, "0123456789abcdef") == 64)
        for (i = 0; i < KHR_POST_KEY; i++) {
            sscanf(kept + 1 + i * 2, "%2x", &v);
            key[i] = (uint8_t)v;
        }
    return 1; /* (a damaged one is a key no server has: the player is asked, not the next server trusted) */
}

static void remember(const char *host, uint16_t port, const uint8_t key[KHR_POST_KEY])
{
    char mark[17], text[96], moved[96];
    int i, last;
    address_mark(mark, host, port);
    last = find_known(mark);
    if (last < 0)
        for (last = 0; last < KNOWN - 1 && *khr_setting(known_name(last), ""); last++)
            ;
    for (i = last; i > 0; i--) {
        snprintf(moved, sizeof moved, "%s", khr_setting(known_name(i - 1), ""));
        khr_setting_set(known_name(i), moved);
    }
    snprintf(text, sizeof text, "%s ", mark);
    digits(text + 17, key, KHR_POST_KEY);
    khr_setting_set(known_name(0), text);
}

/* whether the line's last trouble is about the server that is set now */
int khr_online_is_another(void)
{
    static char host[96];
    uint16_t port;
    return line.trouble == KHR_POST_IS_ANOTHER && khr_post_address(khr_setting("tag_server", ""), host, &port) && port == line.port && !strcmp(host, line.host);
}

void khr_online_accept(void)
{
    char mark[17];
    int i;
    if (!khr_online_is_another())
        return;
    address_mark(mark, line.host, line.port);
    if ((i = find_known(mark)) >= 0) {
        char moved[96];
        for (; i < KNOWN - 1; i++) {
            snprintf(moved, sizeof moved, "%s", khr_setting(known_name(i + 1), ""));
            if (!*moved && !*khr_setting(known_name(i), ""))
                break;
            khr_setting_set(known_name(i), moved);
        }
        if (i == KNOWN - 1)
            khr_setting_set(known_name(i), "");
    }
    khr_post_accept(&line);
}

static void open_line(void)
{
    static uint8_t key[16], known[KHR_POST_KEY];
    const char *loss = getenv("KHR_TAG_LOSS"); /* (a test's, as for the local network) */
    if (!player_key(key)) { /* a key others could guess is worse than none */
        line.state = KHR_POST_OFF;
        line.trouble = KHR_POST_NO_RANDOM;
        return;
    }
    line.loss = loss ? (unsigned int)atoi(loss) : 0;
    is_open = khr_post_open(&line, khr_setting("tag_server", ""), khr_setting("tag_password", ""), key, known_key(known) ? known : NULL);
    memset(key, 0, sizeof key);
}

void khr_online_open(void)
{
    if (is_open || !khr_online_on())
        return;
    if (khr_online_forgetting())
        khr_setting_set_int("tag_forget", 0); /* (it was turned on again: the card is wanted there after all) */
    open_line();
    if (is_open)
        fprintf(stderr, "khrevita: Tag Mode online: asking the server\n");
}

void khr_online_close(void)
{
    if (!is_open)
        return;
    khr_post_close(&line);
    is_open = 0;
    fprintf(stderr, "khrevita: Tag Mode online: closed\n");
}

/* what was typed, without the blanks a keyboard adds */
static const char *trimmed(const char *text)
{
    static char out[96];
    size_t n;
    while (*text == ' ')
        text++;
    snprintf(out, sizeof out, "%s", text);
    for (n = strlen(out); n && out[n - 1] == ' ';)
        out[--n] = 0;
    return out;
}

int khr_online_set_server(const char *text)
{
    static char host[96];
    uint16_t port;
    const char *address = trimmed(text);
    if (*address && !khr_post_address(address, host, &port))
        return 0;
    khr_setting_set("tag_server", address);
    return 1;
}

void khr_online_set_password(const char *text)
{
    khr_setting_set("tag_password", trimmed(text));
}

const char *khr_online_status(void)
{
    static const char *const troubles[] = {"", "No network.", "The server's name was not found.", "The server did not answer.",
                                           "The server did not take the password.", "The server is full.", "The server's host has blocked you.",
                                           "This is not the server you met here before. Ask its host.", "The console has no random numbers to give."};
    if (is_open && line.state == KHR_POST_ON)
        return "Connected.";
    if (is_open || line.trouble)
        return line.trouble ? troubles[line.trouble] : "Connecting...";
    return "";
}

void khr_online_forget(void)
{
    khr_setting_set_int("tag_online", 0);
    if (settled())
        khr_setting_set_int("tag_forget", 1);
}

/* One step, and how long each X25519 takes on this machine (one a step, khr_post.c): a login's are told when it is through. */
static void timed_step(void)
{
    static unsigned int steps;
    static unsigned long long sum, longest;
    const int costly = (line.state == KHR_POST_MAKING_KEY && line.have_room) || (line.state == KHR_POST_LOGGING_IN && line.part);
    const unsigned long long begun = khr_host_counter();
    unsigned long long took;
    if (line.state == KHR_POST_KNOCKING)
        steps = 0, sum = longest = 0;
    khr_post_step(&line);
    if (!costly)
        return;
    took = (khr_host_counter() - begun) * 1000000 / khr_host_counter_hz();
    steps++;
    sum += took;
    longest = took > longest ? took : longest;
    if (line.state == KHR_POST_ON)
        fprintf(stderr, "khrevita: Tag Mode online: the login's %u X25519 steps took %u.%02u ms, the longest %u.%02u ms\n", steps, (unsigned int)(sum / 1000),
                (unsigned int)(sum % 1000 / 10), (unsigned int)(longest / 1000), (unsigned int)(longest % 1000 / 10));
}

void khr_online_step(const uint8_t *mine)
{
    static int state = -1, trouble;
    static unsigned int calls;
    if (!is_open) {
        if (++calls % 64) /* (the settings are not asked at every VBlank) */
            return;
        /* A card to be deleted: at once, wherever the game is, and again at the next start if it could not be done. */
        if (!khr_online_forgetting() || !settled())
            return;
        open_line();
        if (!is_open)
            return;
        fprintf(stderr, "khrevita: Tag Mode online: having the card deleted\n");
        khr_post_forget(&line);
    }
    if (mine)
        khr_post_mine(&line, mine);
    timed_step();
    if (line.met) { /* the first meeting: from now on it has to be this one */
        line.met = 0;
        remember(line.host, line.port, line.known);
    }
    if (line.forgotten) {
        khr_setting_set_int("tag_forget", 0);
        is_open = 0;
        fprintf(stderr, "khrevita: Tag Mode online: the server has deleted the card\n");
        return;
    }
    if ((int)line.state != state || (int)line.trouble != trouble) {
        if (line.state == KHR_POST_ON)
            fprintf(stderr, "khrevita: Tag Mode online: connected (frame %lu)\n", khr_frame_number());
        else if (line.trouble && (int)line.trouble != trouble)
            fprintf(stderr, "khrevita: Tag Mode online: %s (frame %lu)\n", khr_online_status(), khr_frame_number());
        state = (int)line.state;
        trouble = (int)line.trouble;
    }
}

int khr_online_waiting(KhrStation *from, uint8_t card[KHR_AIR_CARD])
{
    return is_open && khr_post_waiting(&line, from, card);
}

void khr_online_taken(void)
{
    khr_post_taken(&line);
}
