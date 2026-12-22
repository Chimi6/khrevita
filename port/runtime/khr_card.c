/* The game card: reads come from the user's ROM file, streamed on demand (the
 * whole ROM is never held in memory). Stands in for the card hardware and the
 * SDK's CPU read loop. */
#include "khr_runtime.h"
#include "../mods/khr_mods.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *rom;
static unsigned long rom_size;

/* The chip id the card reports (command 0xB8): maker 0xc2 (Macronix), the
 * size in MiB minus one in the second byte. */
unsigned int khr_card_chip_id(void)
{
    unsigned int mib = (unsigned int)((rom_size + 0xfffff) >> 20), pow2 = 1;
    if (!rom)
        return 0x00007fc2u;
    while (pow2 < mib)
        pow2 <<= 1;
    return 0xc2u | ((pow2 - 1u) & 0xffu) << 8;
}

static unsigned int rom_read(void *dst, unsigned int offset, unsigned int length)
{
    unsigned int got = 0;
    if (rom && offset < rom_size && fseek(rom, (long)offset, SEEK_SET) == 0)
        got = (unsigned int)fread(dst, 1, length, rom);
    if (got < length) /* past the end reads as erased (0xff), as from the card */
        memset((unsigned char *)dst + got, 0xff, length - got);
    return length;
}

int khr_card_open(const char *path)
{
    long size;
    if (!path)
        return -1;
    rom = fopen(path, "rb");
    if (!rom) {
        perror("khrevita: ROM");
        return -1;
    }
    if (fseek(rom, 0, SEEK_END) == 0 && (size = ftell(rom)) > 0)
        rom_size = (unsigned long)size;
    khr_mods_start(rom_read, (unsigned int)rom_size);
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
    (void)userdata;
    if (getenv("KHR_TRACE_CARD"))
        fprintf(stderr, "khrevita: card read 0x%08x +0x%x -> %p\n", offset, length, buffer);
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
