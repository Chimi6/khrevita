/* Packed file ids. The game opens files inside its packages (containers read
 * by Msg_OpenContainerAndReadHeader, kept on the main heap) by a 32-bit id:
 *     ((container - 0x01ff8000) & 0xfffffc) << 7 | 0x80000000 | index
 * built inline at about 230 call sites. The two routines that unpack it add
 * 0x01ff8000 back, which yields the container's DS address on the DS. Here the
 * container is a host address in the main arena (khr_arena.c), so only its low
 * 24 bits survive the packing; the arena is smaller than 16 MiB, so the host
 * address is rebuilt from those bits relative to the arena's start.
 *
 * These definitions replace the game's C units of the same name (the port wins
 * at link time). Ids pointing outside the main arena (a container in a static
 * data image) are not supported and stop with a message. */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct FSFile FSFile;
typedef struct FSArchive FSArchive;
typedef struct FSFileID FSFileID;
extern int FS_OpenFileDirect(FSFile *file, FSArchive *archive, unsigned int top, unsigned int bottom,
                             FSFileID *id);

void *khr_arena_bound(int arena, int hi);

unsigned char *khr_fileid_container(unsigned int file_id)
{
    unsigned char *lo = khr_arena_bound(0, 0);
    unsigned char *hi = khr_arena_bound(0, 1);
    unsigned int low24 = ((file_id >> 7) & 0xfffffcu) + 0x01ff8000u;
    unsigned char *p = lo + ((low24 - (unsigned int)lo) & 0xffffffu);
    if (p >= hi) {
        fprintf(stderr, "khrevita: packed file id 0x%08x names no container in the main arena\n", file_id);
        abort();
    }
    return p;
}

/* The game's bit-31 tests (the file-id-test patches in port/patches: four file routines, the shared
 * records and ov027's file load requests): on the DS a word with bit 31 set is a packed id, since no
 * address has it. On a host whose own addresses have bit 31 set (the Vita, and the armhf build
 * linked as on the Vita: docs/port/arm.md), a word that points into memory the host owns and at a
 * NUL-terminated printable string is a name. An id may point at such a string by chance (a letter and a
 * NUL are enough, and which ids point into the host's memory moves with every build and start: a field's
 * loading crashed now and then on the Vita, its model's id taken for a name), so a word that unpacks to a
 * container in the main arena -- its archive at +8 the cartridge's, "rom", and the index one of its
 * entries -- is an id first of all. */
#ifdef KHR_HOST_HIGH_POINTERS
int khr_host_owns(const void *p); /* host/vita */

static int unpacks_to_container(unsigned int data)
{
    const unsigned int lo = (unsigned int)khr_arena_bound(0, 0), hi = (unsigned int)khr_arena_bound(0, 1);
    const unsigned int low24 = ((data >> 7) & 0xfffffcu) + 0x01ff8000u;
    const unsigned int c = lo + ((low24 - lo) & 0xffffffu);
    const unsigned char *archive;
    if ((c & 3) || c + 0x10 > hi || (data & 0x1ffu) >= (*(const unsigned short *)(c + 2) & 0x1ffu))
        return 0;
    archive = *(const unsigned char *const *)(c + 8);
    return ((unsigned int)archive & 3) == 0 && khr_host_owns(archive) && khr_host_owns(archive + 3) &&
           (*(const unsigned int *)archive & 0xffffffu) == 0x6d6f72u; /* "rom" */
}
#endif

int khr_is_file_id(unsigned int data)
{
    if (!(data & 0x80000000u))
        return 0;
#ifdef KHR_HOST_HIGH_POINTERS
    if (unpacks_to_container(data))
        return 1;
    if (khr_host_owns((const void *)data)) {
        /* a name: 1-127 printable characters and a NUL (a packed id that lands in host memory
         * would have to point at such a string to be misread) */
        const unsigned char *c = (const unsigned char *)data;
        int n = 0;
        while (n < 128 && c[n] >= 0x20 && c[n] < 0x7f && khr_host_owns(c + n + 1))
            n++;
        if (n > 0 && n < 128 && c[n] == 0)
            return 0;
    }
#endif
    return 1;
}

static unsigned int fat_word(const unsigned char *c, unsigned int index)
{
    unsigned int count = *(const unsigned short *)(c + 2) & 0x1ffu;
    unsigned int table = ((count + 1) / 2) * 4; /* the u16 sector table, padded to 4 */
    return *(const unsigned int *)(c + table + index * 4 + 0x10);
}

/* openFileFromNitroRomArchive: opens entry `index` of the container as a
 * direct image of its archive (sector table at +0x10, sizes after it). */
int openFileFromNitroRomArchive_0202ce60(FSFile *file, unsigned int file_id)
{
    unsigned char *c = khr_fileid_container(file_id);
    unsigned int index = file_id & 0x1ffu;
    unsigned int start = *(unsigned int *)(c + 0xc) + ((unsigned int)*(unsigned short *)(c + 0x10 + index * 2) << 9);
    FSArchive *archive = *(FSArchive **)(c + 8);
    unsigned int length = fat_word(c, index) & 0x7fffffffu;
    if (getenv("KHR_TRACE_FILES"))
        fprintf(stderr, "khrevita: open packed id 0x%08x: container %p entry %u at 0x%08x, 0x%x bytes\n", file_id,
                (void *)c, index, start, length);
    return FS_OpenFileDirect(file, archive, start, start + length, 0);
}

/* func_0202ce18: the entry's "compressed" flag (bit 31 of its size word). */
unsigned int func_0202ce18(unsigned int file_id)
{
    unsigned char *c = khr_fileid_container(file_id);
    return fat_word(c, file_id & 0x1ffu) & 0x80000000u;
}
