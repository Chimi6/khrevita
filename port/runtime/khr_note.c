/* A friend's new note in Tag Mode (docs/port/avatar_sector.md "A new note"). The DS refuses the card of an avatar whose letter the save
 * holds (AddReceivedPlayerCard_020721ec: the same parts and name). Here a card with another note than the letter's is taken once more:
 * its balloon hangs as any, and opening it puts the note into that letter. No second letter, no floor, no scratch card, nothing counted:
 * only the note and the day of the letter's "Last Met" change. Called from the patches in port/patches/ov015. Our own code. */
#include "khr_runtime.h"

#include <stdint.h>
#include <string.h>

#include "khr_hw.h"

#define NAME 11    /* characters, with the 0 */
#define MESSAGE 27 /* likewise */
#define PACKED 0x27

/* A player's card as Tag Mode passes it round and as a letter is read from the save (LoadStoredPlayerCard_020671f4). */
typedef struct {
    uint8_t parts[0x10];
    uint16_t name[NAME], message[MESSAGE];
    uint16_t met; /* year from 2000 (7 bits), month (4), day (5) */
    uint8_t station[6];
    uint8_t rest[8];
    uint8_t made_up; /* +0x6c: nobody's, the game thought it up */
    uint8_t end[3];
} Card;

/* A letter in the save (AppendProfileHistory_02066ff8). */
typedef struct {
    uint8_t name[0xf], message[PACKED];
    uint16_t met;
    uint32_t flags;
    uint8_t parts[0x10];
} Letter;

typedef char card_is_0x70[sizeof(Card) == 0x70 ? 1 : -1];
typedef char letter_is_0x4c[sizeof(Letter) == 0x4c ? 1 : -1];

extern Letter *func_ov002_02066fe0(void); /* the save's first letter */
extern unsigned int DispatchContextCommand_02066c78(unsigned int command, unsigned int value, unsigned int extra, void *buffer);
extern int PackWideChars12_02065ff4(const uint16_t *text, int length, uint8_t *out, int size);
extern int UnpackWideChars12_0206608c(const uint8_t *packed, int length, uint16_t *out, int size);
extern unsigned char data_ov002_0206c470; /* the save's data was changed (DispatchContextCommand_02066c78) */

enum { LETTER = 0, LETTERS = 1 }; /* DispatchContextCommand_02066c78: read one, how many */
#define LETTERS_MOST 90

/* The letter of the card's avatar, the last one if there are several; -1: none, or an avatar that is nobody's. */
static int letter_of(const Card *card, Card *letter)
{
    int i = (int)DispatchContextCommand_02066c78(LETTERS, 0, 0, NULL);
    if (card->made_up)
        return -1;
    if (i > LETTERS_MOST)
        i = LETTERS_MOST;
    while (i-- > 0) {
        DispatchContextCommand_02066c78(LETTER, (unsigned int)i, 0, letter);
        if (!letter->made_up && memcmp(letter->name, card->name, sizeof card->name) == 0 && memcmp(letter->parts, card->parts, sizeof card->parts) == 0)
            return i;
    }
    return -1;
}

/* The card's note as a letter keeps it (the save has room for certain characters only), and whether it is another than the letter's. */
static int new_note(const Card *card, const Card *letter, uint8_t packed[PACKED])
{
    uint16_t text[MESSAGE + 1] = {0}, kept[MESSAGE + 1] = {0};
    int i;
    for (i = 0; i < MESSAGE - 1 && card->message[i]; i++)
        text[i] = card->message[i];
    memset(packed, 0, PACKED);
    PackWideChars12_02065ff4(text, MESSAGE - 1, packed, PACKED);
    if (i == 0)
        return 0; /* none at all: the letter keeps what it has */
    UnpackWideChars12_0206608c(packed, PACKED, kept, MESSAGE * 2);
    for (i = 0; i < MESSAGE - 1; i++) {
        if (kept[i] != letter->message[i])
            return 1;
        if (!kept[i])
            break;
    }
    return 0;
}

/* AddReceivedPlayerCard_020721ec (patch): the save has this avatar's letter; is the card to be taken all the same? One note a day: a
 * server sees to that itself, on the local network the letter's day tells. `today`: Tag Mode's, as the new letters get it. */
int khr_note_wanted(const void *received, unsigned int today)
{
    const Card *card = received;
    uint8_t packed[PACKED];
    Card letter;
    return letter_of(card, &letter) >= 0 && new_note(card, &letter, packed) && (khr_wm_from_server(card->station) || letter.met != today);
}

/* A balloon is opened, or Tag Mode left with it hanging (patches): 1 if the avatar's letter is there and has the note now, 0 if the card
 * is to become a letter as ever (the save is looked at again: the letter may have gone meanwhile). */
int khr_note_keep(const void *hanging)
{
    const Card *card = hanging;
    uint8_t packed[PACKED];
    Card letter;
    const int i = letter_of(card, &letter);
    if (i < 0)
        return 0;
    if (new_note(card, &letter, packed)) {
        Letter *kept = func_ov002_02066fe0() + i;
        memcpy(kept->message, packed, PACKED);
        kept->met = card->met;
        data_ov002_0206c470 = 1;
    }
    return 1;
}

/* --- reading it ---------------------------------------------------------------------------------------------------------- */

extern unsigned char *data_ov015_0207e960; /* Tag Mode's state */
extern unsigned short data_02060500;       /* the buttons just pressed */
extern int CopyRecentTouchPoints_0202b618(void *samples);
extern int func_ov002_0206655c(void); /* the fade is over */
extern void func_ov002_02062014(int on);
extern void StartPanelFadeIn(int screens);
extern void StartPanelFadeOut(int screens);
extern int PlaySoundEffect_0204d924(int archive, int sound);
extern void func_ov002_0206203c(int screens); /* the drawn text goes: -1, both */
extern void func_ov002_020619e8(int upper, int x, int y, int color, const uint16_t *text);
extern void func_ov002_02061af0(int upper, int x, int y, int color, int marked, const uint16_t *text);
extern void DrawPanelTextLine_02061d58(int upper, int x, int y, int color, int marked, int shadow, uint16_t *text, int shadowed);
extern uint16_t *CopyWideStringWithNewline_02066484(uint16_t *out, int size, const uint16_t *text, int at);
extern const uint16_t *func_ov002_020621c4(int text, int bank);
extern void *OS_SNPrintf_0202e080(uint16_t *out, unsigned int size, const uint16_t *format, ...);
extern void *func_ov027_020b90a4(void *container, int id);
extern void func_ov027_020b9580(void *container, void *element, int shown);
extern void func_ov002_020621e4(void);

#define CARDS 0xcf58
#define CHOSEN 0xec
#define UPPER_OBJECTS (0x5ac + 0x98) /* PanelContext.objMain (InitPanelMainScreen_0206e730) */

enum { SHUT, OPENS, FADES_IN, READ, FADES_OUT };
static int reading;

int khr_note_reading(void)
{
    return reading != SHUT;
}

void khr_note_reset(void)
{
    reading = SHUT;
}

static uint16_t *wide(uint16_t out[0x40], const char *text)
{
    int i;
    for (i = 0; i < 0x3f && text[i]; i++)
        out[i] = (uint8_t)text[i];
    out[i] = 0;
    return out;
}

/* OpenResultPanel_02071ab4 (patch), once the upper screen stands with the avatar: the letter's words (ShowPlayerCardSummary_0206f048),
 * without what a first letter brings. The other screen says how to go on, where the scratch card would be. */
void khr_note_open(void)
{
    volatile uint32_t *const lower = (volatile uint32_t *)(khr_hw_io + 0x1000);
    uint8_t *const state = data_ov015_0207e960;
    const Card *card = (const Card *)(const void *)(state + CARDS) + *(const int *)(const void *)(state + CHOSEN);
    uint16_t line[0x40] = {0};
    int i;
    for (i = 0; i < 2; i++) /* the floor and the scratch card among the gifts */
        func_ov027_020b9580(state + UPPER_OBJECTS, func_ov027_020b90a4(state + UPPER_OBJECTS, i), 0);
    func_ov002_0206203c(-1);
    func_ov002_020619e8(1, 0x10, 0xc, 0xc, CopyWideStringWithNewline_02066484(line, sizeof line, card->message, 0xd));
    OS_SNPrintf_0202e080(line, 0x40, func_ov002_020621c4(0x27, 0), card->name); /* "You met ...!" */
    func_ov002_02061af0(1, 0x1c, 0x8f, 2, 6, line);
    func_ov002_020619e8(1, 0x1c, 0x9b, 2, wide(line, "There is a new note for you."));
    func_ov002_020619e8(1, 0x1c, 0xa7, 2, wide(line, "It is now in the letter you have."));
    DrawPanelTextLine_02061d58(0, 0x80, 0x32, 2, 6, 10, wide(line, "Touch here, or press a button."), 0);
    *lower = (*lower & ~0x1f00u) | 0xe00; /* the text over the sky, without its nearest clouds and the balloons */
    reading = OPENS;
}

/* func_ov015_02071bec (patch): Tag Mode's step in place of the scratch card's; 0 once the letter has been put away. */
int khr_note_step(void)
{
    static int touched;
    uint16_t samples[4 * 4];
    const int touch = CopyRecentTouchPoints_0202b618(samples) != 0, touches = touch && !touched;
    touched = touch;
    switch (reading) {
    case OPENS:
        func_ov002_02062014(1);
        StartPanelFadeIn(3);
        reading = FADES_IN;
        break;
    case FADES_IN:
        if (func_ov002_0206655c())
            reading = READ;
        break;
    case READ:
        if (!(data_02060500 & 3) && !touches) /* A, B */
            break;
        PlaySoundEffect_0204d924(2, 1);
        StartPanelFadeOut(3);
        reading = FADES_OUT;
        break;
    case FADES_OUT:
        if (func_ov002_0206655c()) {
            func_ov002_020621e4();
            reading = SHUT;
            return 0;
        }
        break;
    }
    return 1;
}
