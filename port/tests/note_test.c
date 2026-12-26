/* A friend's new note (runtime/khr_note.c) on a save of the test's own, with stand-ins for the game's routines: which letter gets it, when,
 * and that nothing beside its note and day is written. The game itself: tools/tagtest.py, tools/tagservertest.py. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "khr_hw.h"
#include "khr_runtime.h"

static int failed;
#define CHECK(x) do { if (!(x)) printf("line %d: %s\n", __LINE__, #x), failed = 1; } while (0)

#define SIZE 0x4c
#define ROOM (90 * SIZE)
static struct { uint8_t letters[ROOM], behind[64]; } save, before;
static unsigned int count;
unsigned char data_ov002_0206c470;

void *func_ov002_02066fe0(void) { return save.letters; }

/* as the game's (characters below 0x200 only; any other becomes a NUL of page 0xf0 there, a "?" here) */
int PackWideChars12_02065ff4(const uint16_t *text, int length, uint8_t *out, int size)
{
    int i, n = 0;
    for (i = 0; i < length && n + 2 < size; i += 2, n += 3) {
        const unsigned int a = text[i] < 0x200 ? text[i] : '?', b = text[i + 1] < 0x200 ? text[i + 1] : '?';
        out[n] = (uint8_t)a, out[n + 1] = (uint8_t)b, out[n + 2] = (uint8_t)((a & 0xf00) >> 4 | b >> 8);
    }
    return n;
}

int UnpackWideChars12_0206608c(const uint8_t *in, int length, uint16_t *out, int size)
{
    int i, n = 0;
    for (i = 0; i < length && n + 1 < size; i += 3, n += 2)
        out[n] = (uint16_t)(in[i] | (in[i + 2] & 0xf0) << 4), out[n + 1] = (uint16_t)(in[i + 1] | (in[i + 2] & 15) << 8);
    return n;
}

unsigned int DispatchContextCommand_02066c78(unsigned int command, unsigned int i, unsigned int extra, void *out)
{
    const uint8_t *l = save.letters + i * SIZE;
    uint8_t *c = out;
    (void)extra;
    if (command == 1)
        return count;
    CHECK(command == 0 && i < 90);
    memset(c, 0, 0x70);
    UnpackWideChars12_0206608c(l, 0xf, (uint16_t *)(void *)(c + 0x10), 0x16);
    UnpackWideChars12_0206608c(l + 0xf, 0x27, (uint16_t *)(void *)(c + 0x26), 0x36);
    memcpy(c + 0x5c, l + 0x36, 2);
    memcpy(c, l + 0x3c, 16);
    c[0x6c] = l[0x3b] & 1;
    return 0;
}

static int server;
int khr_wm_from_server(const unsigned char station[6]) { (void)station; return server; }

/* what only the screen needs */
unsigned char khr_hw_io[KHR_IO_SIZE], *data_ov015_0207e960;
unsigned short data_02060500;
int CopyRecentTouchPoints_0202b618(void *p) { (void)p; return 0; }
int func_ov002_0206655c(void) { return 1; }
void func_ov002_02062014(int on) { (void)on; }
void StartPanelFadeIn(int s) { (void)s; }
void StartPanelFadeOut(int s) { (void)s; }
int PlaySoundEffect_0204d924(int a, int s) { return a + s; }
void func_ov002_0206203c(int s) { (void)s; }
void func_ov002_020619e8(int u, int x, int y, int c, const uint16_t *t) { (void)u, (void)x, (void)y, (void)c, (void)t; }
void func_ov002_02061af0(int u, int x, int y, int c, int m, const uint16_t *t) { (void)u, (void)x, (void)y, (void)c, (void)m, (void)t; }
void DrawPanelTextLine_02061d58(int u, int x, int y, int c, int m, int s, uint16_t *t, int d) { (void)u, (void)x, (void)y, (void)c, (void)m, (void)s, (void)t, (void)d; }
uint16_t *CopyWideStringWithNewline_02066484(uint16_t *o, int n, const uint16_t *t, int at) { (void)n, (void)t, (void)at; return o; }
const uint16_t *func_ov002_020621c4(int t, int b) { (void)t, (void)b; return NULL; }
void *OS_SNPrintf_0202e080(uint16_t *o, unsigned int n, const uint16_t *f, ...) { (void)n, (void)f; return o; }
void *func_ov027_020b90a4(void *c, int id) { (void)id; return c; }
void func_ov027_020b9580(void *c, void *e, int s) { (void)c, (void)e, (void)s; }
void func_ov002_020621e4(void) {}

static uint8_t *card(int who, const char *note, unsigned int met)
{
    static uint8_t c[0x70];
    int i;
    memset(c, 0, sizeof c);
    c[0] = (uint8_t)who;
    c[0x10] = (uint8_t)('A' + who % 26);
    for (i = 0; note[i]; i++)
        c[0x26 + i * 2] = (uint8_t)note[i];
    c[0x5c] = (uint8_t)met, c[0x5d] = (uint8_t)(met >> 8);
    return c;
}

static void letter(unsigned int at, int who, const char *note, unsigned int met)
{
    uint8_t *l = save.letters + at * SIZE;
    const uint8_t *c = card(who, note, met);
    PackWideChars12_02065ff4((const uint16_t *)(const void *)(c + 0x10), 10, l, 0xf);
    PackWideChars12_02065ff4((const uint16_t *)(const void *)(c + 0x26), 26, l + 0xf, 0x27);
    memcpy(l + 0x36, c + 0x5c, 2);
    l[0x38] = 0x5a, l[0x39] = 0xc3, l[0x3a] = 0x5a, l[0x3b] = 0; /* its floor and flags */
    memcpy(l + 0x3c, c, 16);
}

static void fresh(unsigned int n)
{
    unsigned int i;
    memset(&save, 0x77, sizeof save);
    for (i = 0; i < n; i++)
        letter(i, (int)i, "old", 5);
    count = n;
    data_ov002_0206c470 = 0;
    before = save;
}

/* nothing written but the note and the day of one letter (-1: nothing at all) */
static int only(int at)
{
    if (at >= 0)
        memcpy(before.letters + at * SIZE + 0xf, save.letters + at * SIZE + 0xf, 0x29);
    return memcmp(&save, &before, sizeof save) == 0;
}

int main(void)
{
    static const char full[] = "abcdefghijklmnopqrstuvwxyz";
    uint8_t c[0x70];

    fresh(90);
    CHECK(!khr_note_wanted(card(89, "old", 0), 6) && !khr_note_wanted(card(95, "new", 0), 6)); /* the same note; a stranger */
    CHECK(!khr_note_wanted(card(89, "", 0), 6));                                               /* a note taken away */
    CHECK(khr_note_wanted(card(89, "new", 0), 6) && khr_note_wanted(card(89, "ol", 0), 6) && khr_note_wanted(card(89, "older", 0), 6));
    CHECK(!khr_note_wanted(card(89, "new", 0), 5)); /* one a day on the local network, a server counts itself */
    server = 1;
    CHECK(khr_note_wanted(card(89, "new", 0), 5) && !khr_note_wanted(card(89, "old", 0), 5));
    server = 0;
    CHECK(only(-1) && !data_ov002_0206c470);

    /* the last of 90, 26 characters */
    CHECK(khr_note_keep(card(89, full, 6)) && count == 90 && data_ov002_0206c470 && only(89));
    CHECK(save.letters[89 * SIZE + 0x36] == 6 && !khr_note_wanted(card(89, full, 0), 7));

    /* no letter (any more): as ever; an avatar that is nobody's: as ever */
    fresh(3);
    CHECK(!khr_note_keep(card(3, "new", 6)) && only(-1));
    memcpy(c, card(1, "new", 6), sizeof c);
    c[0x6c] = 1;
    CHECK(!khr_note_wanted(c, 6) && !khr_note_keep(c) && only(-1));
    save.letters[1 * SIZE + 0x3b] = before.letters[1 * SIZE + 0x3b] = 1;
    CHECK(!khr_note_wanted(card(1, "new", 6), 6) && !khr_note_keep(card(1, "new", 6)) && only(-1));

    /* two alike: the later one, also for what counts as new */
    fresh(5);
    letter(3, 1, "newer", 5);
    before = save;
    CHECK(!khr_note_wanted(card(1, "newer", 0), 6) && khr_note_wanted(card(1, "old", 0), 6));
    CHECK(khr_note_keep(card(1, "newest", 6)) && only(3) && khr_note_keep(card(1, "newest", 9)) && only(3) && save.letters[3 * SIZE + 0x36] == 6);

    /* a character the save cannot hold makes a note new once, not for ever; what stands behind a note's end counts for nothing */
    fresh(2);
    memcpy(c, card(1, "ab", 6), sizeof c);
    c[0x27] = 0x4e;
    CHECK(khr_note_wanted(c, 6) && khr_note_keep(c) && !khr_note_wanted(c, 7) && only(1));
    memcpy(c, card(0, "old", 6), sizeof c);
    c[0x30] = 'x';
    CHECK(!khr_note_wanted(c, 6));

    /* a number of letters no save has; no end to a note */
    fresh(90);
    count = 127;
    CHECK(!khr_note_keep(card(99, "new", 6)) && khr_note_keep(card(0, "new", 6)) && only(0));
    memset(c, 0x41, sizeof c);
    memcpy(c, card(4, "", 6), 0x26);
    c[0x6c] = 0;
    CHECK(khr_note_keep(c) && only(4));
    CHECK(!khr_note_reading());
    puts(failed ? "note_test: FAILED" : "note_test: ok");
    return failed;
}
