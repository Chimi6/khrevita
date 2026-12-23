/* The game card: reads come from the user's ROM file, on demand and through a bounded cache (the
 * whole ROM is never held in memory). Stands in for the card hardware and the
 * SDK's CPU read loop.
 *
 * The game reads 512 bytes to 1 KiB at a time, and on the Vita each first read of a place costs 3 to 9 ms: an effect
 * or a model loaded in a fight held the picture for 60 to 100 ms (docs/port/vita.md, "Stalls in fights"). So:
 *   - what was read stays, in blocks of 32 KiB, the least recently used one given up (KHR_CARD_CACHE=<MiB>, 16; 0: none);
 *   - the files that fights read from (`ahead`, some 37 MiB) are read once after the start by a thread of the host's
 *     that then ends (KHR_CARD_AHEAD=0: not; by default only where the host has such a thread).
 * The game sees the same bytes from the same call either way. */
#include "khr_runtime.h"
#include "../mods/khr_mods.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __vita__
#include <psp2/io/fcntl.h>
#endif

#define BLOCK 0x8000u
#define BLOCKS (0x20000000u / BLOCK) /* the largest DS card, 512 MiB */
#define AHEAD_RUN 4u                 /* blocks read ahead at a time */

static volatile int rom = -1; /* another once it had to be opened again (must_read) */
static volatile int reopened;
static char rom_path[512];
static unsigned long rom_size;

static unsigned char *volatile block_at[BLOCKS]; /* a block's bytes, once they are all there */
static unsigned char ahead_wanted[BLOCKS / 8];
static unsigned char *ahead_memory;
static unsigned int ahead_blocks;

static unsigned char *lru_memory;
static unsigned int lru_count, lru_used, lru_clock;
static struct {
    unsigned int block, used;
} *lru;
static int lru_busy;

/* The chip id the card reports (command 0xB8): maker 0xc2 (Macronix), the
 * size in MiB minus one in the second byte. */
unsigned int khr_card_chip_id(void)
{
    unsigned int mib = (unsigned int)((rom_size + 0xfffff) >> 20), pow2 = 1;
    if (rom < 0)
        return 0x00007fc2u;
    while (pow2 < mib)
        pow2 <<= 1;
    return 0xc2u | ((pow2 - 1u) & 0xffu) << 8;
}

static int file_open(void);

/* KHR_CARD_FAIL=<n>[,<m>] (tests): the reads from the n-th on fail, m of them (1), or till the file is opened again (m 0). */
static int test_failure(void)
{
    static int from = -1, count = 1, reads;
    if (from < 0) {
        const char *env = getenv("KHR_CARD_FAIL");
        from = env ? atoi(env) : 0;
        if (env && strchr(env, ','))
            count = atoi(strchr(env, ',') + 1);
    }
    if (!from || __sync_add_and_fetch(&reads, 1) < from)
        return 0;
    if (!count)
        return !reopened;
    return reads < from + count;
}

/* `length` bytes at `offset` of the file into `dst`; what lies beyond the file's end reads as erased (0xff), as from the card.
 * 0 when the file cannot be read (the rest is 0xff then). */
static int file_read(int fd, unsigned char *dst, unsigned int offset, unsigned int length)
{
    unsigned int got = 0;
    int good = 1;
    while (got < length && offset + got < rom_size) {
        int n = -1;
        if (fd >= 0 && !test_failure())
#ifdef __vita__
            n = sceIoPread(fd, dst + got, length - got, (SceOff)(offset + got));
#else
            n = (int)pread(fd, dst + got, length - got, (off_t)(offset + got));
#endif
        if (n <= 0) {
            good = 0;
            break;
        }
        got += (unsigned int)n;
    }
    if (got < length)
        memset(dst + got, 0xff, length - got);
    return good;
}

/* The same for the game, which cannot go on without its data: a read that fails (the console just awake, its card not ready or
 * the file's handle gone with the sleep) is tried again, the file opened anew, for up to TRIES * 20 ms. The old handle stays
 * open: another thread may be reading by it, and its number must not come to mean another file. */
#define TRIES 500
static int must_read(unsigned char *dst, unsigned int offset, unsigned int length)
{
    int i;
    if (file_read(rom, dst, offset, length))
        return 1;
    fprintf(stderr, "khrevita: ROM: 0x%x bytes at 0x%x could not be read; trying again\n", length, offset);
    for (i = 0; i < TRIES; i++) {
        if (reopened < 16) {
            const int fd = file_open();
            if (fd >= 0) {
                rom = fd;
                reopened++;
            }
        }
        if (file_read(rom, dst, offset, length)) {
            fprintf(stderr, "khrevita: ROM: read after %d tries\n", i + 1);
            return 1;
        }
        khr_host_sleep_ms(20);
    }
    fprintf(stderr, "khrevita: ROM: 0x%x bytes at 0x%x cannot be read\n", length, offset);
    return 0;
}

static int file_open(void)
{
#ifdef __vita__
    return sceIoOpen(rom_path, SCE_O_RDONLY, 0);
#else
    return open(rom_path, O_RDONLY | O_CLOEXEC);
#endif
}

/* The block read into the place of the one not used for longest. */
static const unsigned char *lru_load(unsigned int block)
{
    unsigned int i, at = 0;
    unsigned char *p;
    if (lru_used < lru_count) {
        at = lru_used++;
    } else {
        for (i = 1; i < lru_count; i++)
            if (lru_clock - lru[i].used > lru_clock - lru[at].used)
                at = i;
        /* the reading ahead may have put its own copy there since */
        __sync_bool_compare_and_swap(&block_at[lru[at].block], lru_memory + at * BLOCK, NULL);
    }
    p = lru_memory + at * BLOCK;
    lru[at].block = block;
    lru[at].used = lru_clock;
    if (!must_read(p, block * BLOCK, BLOCK))
        return p; /* not kept: the next read of it asks the card again */
    __sync_bool_compare_and_swap(&block_at[block], NULL, p);
    return p;
}

static unsigned int rom_read(void *dst, unsigned int offset, unsigned int length)
{
    unsigned char *to = dst;
    unsigned int left = length;
    if (!lru_count || offset >= rom_size || length > rom_size - offset || __sync_lock_test_and_set(&lru_busy, 1)) {
        must_read(to, offset, length);
        return length;
    }
    lru_clock++;
    while (left) {
        const unsigned int block = offset / BLOCK, in = offset % BLOCK;
        const unsigned int n = left < BLOCK - in ? left : BLOCK - in;
        const unsigned char *p = block_at[block];
        if (p) {
            __sync_synchronize();
            if (p >= lru_memory && p < lru_memory + lru_count * BLOCK)
                lru[(unsigned int)(p - lru_memory) / BLOCK].used = lru_clock;
        } else if (n == BLOCK) { /* large reads go straight to where they are wanted */
            const unsigned int whole = left / BLOCK * BLOCK;
            must_read(to, offset, whole);
            to += whole;
            offset += whole;
            left -= whole;
            continue;
        } else {
            p = lru_load(block);
        }
        memcpy(to, p + in, n);
        to += n;
        offset += n;
        left -= n;
    }
    __sync_lock_release(&lru_busy);
    return length;
}

/* The files read ahead: all below these folders of the card (events, enemies, battle, motions, menus, effects, fonts). */
static const char *const ahead[] = {"ev", "en", "ba", "mo", "ui", "sf", "db", "text"};

static unsigned int u32_at(const unsigned char *p)
{
    return p[0] | (unsigned int)p[1] << 8 | (unsigned int)p[2] << 16 | (unsigned int)p[3] << 24;
}

/* Marks the blocks of the files below folder `dir`; only those in `ahead` for the root. */
static void ahead_mark(const unsigned char *fnt, unsigned int fnt_size, const unsigned char *fat, unsigned int files,
                       unsigned int dir, int depth)
{
    const unsigned int entry = (dir & 0xfff) * 8;
    unsigned int at, id;
    if (depth > 8 || entry + 8 > fnt_size)
        return;
    at = u32_at(fnt + entry);
    id = fnt[entry + 4] | (unsigned int)fnt[entry + 5] << 8;
    while (at < fnt_size && fnt[at]) {
        const unsigned int n = fnt[at] & 127, folder = fnt[at] & 128;
        const char *name = (const char *)fnt + at + 1;
        unsigned int i;
        if (at + 1 + n + (folder ? 2 : 0) > fnt_size)
            return;
        at += 1 + n;
        if (folder) {
            const unsigned int sub = fnt[at] | (unsigned int)fnt[at + 1] << 8;
            int wanted = depth > 0;
            at += 2;
            for (i = 0; !wanted && i < sizeof ahead / sizeof ahead[0]; i++)
                wanted = strlen(ahead[i]) == n && !memcmp(ahead[i], name, n);
            if (wanted)
                ahead_mark(fnt, fnt_size, fat, files, sub, depth + 1);
        } else {
            if (depth > 0 && id < files) {
                const unsigned int from = u32_at(fat + id * 8), to = u32_at(fat + id * 8 + 4);
                for (i = from / BLOCK; from < to && to <= rom_size && i <= (to - 1) / BLOCK; i++) {
                    ahead_blocks += !(ahead_wanted[i / 8] >> i % 8 & 1);
                    ahead_wanted[i / 8] |= (unsigned char)(1u << i % 8);
                }
            }
            id++;
        }
    }
}

/* The host's thread: with a file of its own, so that the game's reads wait for one run at most. */
static void ahead_read(void)
{
    const int fd = file_open();
    unsigned char *to = ahead_memory;
    unsigned int i, n, k;
    if (fd < 0)
        return;
    if (khr_host_card_thread(NULL))
        khr_host_sleep_ms(4000); /* the start's own reads first */
    for (i = 0; i < BLOCKS; i += n) {
        for (n = 0; n < AHEAD_RUN && i + n < BLOCKS && (ahead_wanted[(i + n) / 8] >> (i + n) % 8 & 1); n++)
            ;
        if (!n) {
            n = 1;
            continue;
        }
        if (!file_read(fd, to, i * BLOCK, n * BLOCK)) { /* (awake from a sleep) the game reads what is missing itself */
            fprintf(stderr, "khrevita: card: the reading ahead ended early\n");
            break;
        }
        __sync_synchronize();
        for (k = 0; k < n; k++, to += BLOCK)
            block_at[i + k] = to;
    }
#ifdef __vita__
    sceIoClose(fd);
#else
    close(fd);
#endif
}

static void ahead_start(void)
{
    const char *env = getenv("KHR_CARD_AHEAD");
    unsigned char head[0x50], *fnt = NULL, *fat = NULL;
    unsigned int fnt_size, fat_size;
    int threaded;
    if (env ? !atoi(env) : !khr_host_card_thread(NULL))
        return;
    file_read(rom, head, 0, sizeof head);
    fnt_size = u32_at(head + 0x44);
    fat_size = u32_at(head + 0x4c);
    if (fnt_size < 0x400000 && fat_size < 0x400000 && (fnt = malloc(fnt_size + 1u)) && (fat = malloc(fat_size + 1u))) {
        file_read(rom, fnt, u32_at(head + 0x40), fnt_size);
        file_read(rom, fat, u32_at(head + 0x48), fat_size);
        ahead_mark(fnt, fnt_size, fat, fat_size / 8, 0, 0);
    }
    free(fnt);
    free(fat);
    if (!ahead_blocks || !(ahead_memory = khr_host_card_memory(ahead_blocks * BLOCK)))
        return;
    threaded = khr_host_card_thread(ahead_read);
    if (!threaded)
        ahead_read();
    fprintf(stderr, "khrevita: card: %u KiB read ahead%s\n", ahead_blocks * (BLOCK / 1024), threaded ? " by a thread" : "");
}

int khr_card_open(const char *path)
{
    const char *env = getenv("KHR_CARD_CACHE");
    unsigned int mib = env ? (unsigned int)atoi(env) : 16;
    long long size;
    if (!path)
        return -1;
    snprintf(rom_path, sizeof rom_path, "%s", path);
    rom = file_open();
    if (rom < 0) {
        fprintf(stderr, "khrevita: ROM: %s cannot be opened\n", path);
        return -1;
    }
#ifdef __vita__
    size = sceIoLseek(rom, 0, SCE_SEEK_END);
#else
    size = lseek(rom, 0, SEEK_END);
#endif
    if (size > 0 && size <= (long long)BLOCKS * BLOCK)
        rom_size = (unsigned long)size;
    if (mib > 64)
        mib = 64;
    if (mib && (lru = calloc(mib * (0x100000 / BLOCK), sizeof *lru)) && (lru_memory = khr_host_card_memory(mib << 20)))
        lru_count = mib * (0x100000 / BLOCK);
    khr_mods_start(rom_read, (unsigned int)rom_size); /* its many small reads first: beside the reading ahead they took 2 s for 0.2 */
    if (lru_count)
        ahead_start();
    return 0;
}

unsigned int khr_card_read(void *dst, unsigned int offset, unsigned int length)
{
    if (khr_mods_rom && khr_mods_rom_read(dst, offset, length))
        return length;
    return rom_read(dst, offset, length);
}

/* CARDi_ReadRomWithCPU (func_02009c4c, no US C unit): copies `length` bytes at
 * ROM `offset` into `buffer` with the CPU. Returns the length read. */
int func_02009c4c(void *userdata, void *buffer, unsigned int offset, unsigned int length)
{
    static int trace = -1;
    (void)userdata;
    if (trace < 0)
        trace = getenv("KHR_TRACE_CARD") != NULL;
    if (trace)
        fprintf(stderr, "khrevita: card read 0x%08x +0x%x -> %p (frame %lu)\n", offset, length, buffer, khr_frame_number());
    return (int)khr_card_read(buffer, offset, length);
}

/* CARDi_IsDmaReadable (func_02009e00, a C unit the port replaces): whether a
 * ROM read can go by card DMA (channel, 32-byte aligned destination, 512-byte
 * blocks), which on the DS is driven by the card's data-ready interrupt. There
 * is no card hardware natively, so every read takes the CPU path
 * (func_02009c4c above). */
int func_02009e00(unsigned int channel, unsigned int dst, unsigned int src, unsigned int size)
{
    (void)channel;
    (void)dst;
    (void)src;
    (void)size;
    return 0;
}
