/* Tag Mode's server (khr_post.c) joined to the settings and to the wireless manager (khr_wm.c). Our own code. */
#ifndef KHR_ONLINE_H
#define KHR_ONLINE_H

#include "khr_air.h"

int khr_online_on(void); /* the setting tag_online, with an address and a password */
void khr_online_open(void);
void khr_online_close(void);
/* Once a VBlank, in Tag Mode or not. `mine`: the player's card as the game made it, NULL when there is none now. */
void khr_online_step(const uint8_t *mine);
int khr_online_open_now(void);
/* Somebody's card is here for the game to meet; khr_online_taken once it has. */
int khr_online_waiting(KhrStation *from, uint8_t card[KHR_AIR_CARD]);
void khr_online_taken(void);

/* From the settings menu: 0 when it cannot be an address. */
int khr_online_set_server(const char *text);
void khr_online_set_password(const char *text);
/* For the settings menu: how it stands, in a few words; the card's removal, which goes on until the server has done it. */
const char *khr_online_status(void);
void khr_online_forget(void);
int khr_online_forgetting(void);
/* The server's lasting key is not the one it had at the first meeting; khr_online_accept: the player says that this is right. */
int khr_online_is_another(void);
void khr_online_accept(void);

#endif
