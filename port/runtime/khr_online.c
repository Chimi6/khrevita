/* Tag Mode over a server somebody runs (khr_online.h; docs/port/avatar_sector.md "Over the internet"). Settings: tag_online
 * (off), tag_server (name or IPv4 address, with :port or not), tag_password (the room's); tag_key is made here once and is
 * how the server knows this player again, tag_forget stands while the server has still to delete the card. */
#include "khr_online.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_post.h"
#include "khr_runtime.h"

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
static void player_key(uint8_t key[16])
{
    static char text[33];
    const char *kept = khr_setting("tag_key", "");
    unsigned int i, v;
    if (strlen(kept) == 32 && strspn(kept, "0123456789abcdef") == 32) {
        for (i = 0; i < 16; i++) {
            sscanf(kept + i * 2, "%2x", &v);
            key[i] = (uint8_t)v;
        }
        return;
    }
    khr_net_random(key, 16);
    for (i = 0; i < 16; i++)
        snprintf(text + i * 2, 3, "%02x", key[i]);
    khr_setting_set("tag_key", text);
}

static void open_line(void)
{
    static uint8_t key[16];
    const char *loss = getenv("KHR_TAG_LOSS"); /* (a test's, as for the local network) */
    player_key(key);
    line.loss = loss ? (unsigned int)atoi(loss) : 0;
    is_open = khr_post_open(&line, khr_setting("tag_server", ""), khr_setting("tag_password", ""), key);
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
                                           "The server did not take the password.", "The server is full.", "The server's host has blocked you."};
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
    khr_post_step(&line);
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
