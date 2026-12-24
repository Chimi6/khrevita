/* The cartridge's backup memory (the save chip), as the ARM7 serves it over
 * PXI tag 11 (FS) for the ARM9's CARD library (CARDi_Request).
 *
 * Adapted from khdays-port port/runtime/core/arm7.c (card_service and
 * backup_identify), commit 2037f79a171524eafcf40a1d641b16da14667a64, MIT,
 * Copyright (c) 2026 Yokimitsuro and contributors. Simplified: no save slots
 * view; the file is written once a save's writes are through (khr_backup_flush).
 *
 * Protocol: every request word carries the error bit. 0 INIT is followed by the
 * address of the shared CARDiCommandArg (a host pointer here: data words are
 * whole); then 2 IDENTIFY (type at +4: device in bits 0-7, log2 size in bits
 * 8-15), 6 read, 7 write, 8 program, 9 verify (src +0x0c, dst +0x10, len
 * +0x14). The result goes to +0 and the request comes back with the error bit.
 *
 * The chip lives in memory, loaded from the save file at IDENTIFY: $KHR_SAVE,
 * else $XDG_DATA_HOME/khrevita/recoded.sav (~/.local/share/khrevita/...). A
 * missing file is a blank chip (all ones). */
#include "khr_runtime.h"
#include "khr_saves.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define TAG_FS 11

static volatile uint32_t *cmd;
static int expect_address;
static uint8_t *chip;
static uint32_t chip_size, chip_device;
static char path[512];

static const char *save_path(void)
{
    const char *env, *home;
    if (path[0])
        return path;
    if ((env = getenv("KHR_SAVE")) && *env) {
        snprintf(path, sizeof path, "%s", env);
    } else if ((env = getenv("XDG_DATA_HOME")) && *env) {
        snprintf(path, sizeof path, "%s/khrevita", env);
        mkdir(path, 0755);
        strncat(path, "/recoded.sav", sizeof path - strlen(path) - 1);
    } else {
        home = getenv("HOME");
        snprintf(path, sizeof path, "%s/.local/share/khrevita", home ? home : ".");
        mkdir(path, 0755);
        strncat(path, "/recoded.sav", sizeof path - strlen(path) - 1);
    }
    return path;
}

static void identify(uint32_t type)
{
    FILE *f;
    chip_device = type & 0xff;
    chip_size = 1u << ((type >> 8) & 0xff);
    free(chip);
    chip = malloc(chip_size);
    if (!chip) {
        fprintf(stderr, "khrevita: no memory for a 0x%x-byte backup chip\n", chip_size);
        abort();
    }
    memset(chip, 0xff, chip_size);
    if ((f = fopen(save_path(), "rb"))) {
        size_t n = fread(chip, 1, chip_size, f);
        fclose(f);
        fprintf(stderr, "khrevita: backup chip type 0x%x, %u bytes, %lu from %s\n", type, chip_size, (unsigned long)n, path);
    } else {
        fprintf(stderr, "khrevita: backup chip type 0x%x, %u bytes, blank (no %s)\n", type, chip_size, path);
    }
}

static int write_file(void)
{
    char tmp[530];
    FILE *f;
    int good;
    snprintf(tmp, sizeof tmp, "%s.tmp", save_path());
    if (!(f = fopen(tmp, "wb")))
        return 0;
    good = fwrite(chip, 1, chip_size, f) == chip_size;
    good &= fclose(f) == 0;
    return good && rename(tmp, path) == 0;
}

/* Tried for two seconds: the console may just be awake again and its card not ready. */
static void commit(void)
{
    int i;
    for (i = 0; i < 40; i++) {
        if (write_file())
            return;
        if (i == 0)
            fprintf(stderr, "khrevita: the save %s could not be written (%s); trying again\n", path, strerror(errno));
        khr_host_sleep_ms(50);
    }
    fprintf(stderr, "khrevita: the save %s could not be written (%s)\n", path, strerror(errno));
}

static unsigned long written_at; /* the frame of the last write, + 1 */
static int unwritten;            /* the chip has what the file has not */

/* The game saves in some 120 writes of 256 bytes, each verified. The whole file after each took the Vita 8 seconds of a standing picture, and left half a
 * save on the card in between: it is written once no write has come for QUIET frames, and before the program ends or starts again. */
enum { QUIET = 6 };
void khr_backup_flush(void)
{
    if (!unwritten)
        return;
    unwritten = 0;
    commit();
    if (getenv("KHR_TRACE_PXI"))
        fprintf(stderr, "khrevita: frame %lu: save written to %s\n", khr_frame_number(), path);
}

void khr_backup_vblank(void)
{
    if (unwritten && khr_frame_number() - (written_at - 1) >= QUIET)
        khr_backup_flush();
}

int khr_backup_busy(void)
{
    return written_at && khr_frame_number() - (written_at - 1) < 30;
}

/* Before the first write of a save (they come in several; ten seconds without one end it): the chip as it still is, kept (khr_saves.c). Headless runs
 * only with KHR_SAVE_BACKUPS=1. */
static void keep_before(void)
{
    const char *env = getenv("KHR_SAVE_BACKUPS");
    if (env && *env ? !atoi(env) : khr_headless())
        return;
    if (chip && (!written_at || khr_frame_number() - (written_at - 1) > 600))
        khr_saves_keep(save_path(), chip, chip_size);
}

int khr_backup_look(void)
{
    return khr_saves_look(save_path());
}

int khr_backup_go_back(int i)
{
    khr_backup_flush();
    return chip && khr_saves_restore(save_path(), i, chip, chip_size);
}

static int in_chip(uint32_t offset, uint32_t length)
{
    return chip && offset <= chip_size && length <= chip_size - offset;
}

void khr_backup_request(uint32_t data, uint32_t err)
{
    uint32_t result = 0, src, dst, len, i;
    if (!err)
        return;
    if (expect_address) {
        cmd = (volatile uint32_t *)(uintptr_t)data;
        expect_address = 0;
        khr_pxi_reply(TAG_FS, 0, 1);
        return;
    }
    if (data == 0) {
        expect_address = 1;
        return;
    }
    if (!cmd) {
        fprintf(stderr, "khrevita: backup request %u before INIT\n", data);
        return;
    }
    src = cmd[3];
    dst = cmd[4];
    len = cmd[5];
    if (getenv("KHR_TRACE_PXI"))
        fprintf(stderr, "khrevita: backup request %u src 0x%08x dst 0x%08x len 0x%x\n", data, src, dst, len);
    switch (data) {
    case 2:
        identify(cmd[1]);
        break;
    case 6:
        if (!in_chip(src, len))
            result = 2; /* CARD_RESULT_INVALID_PARAM */
        else
            memcpy((void *)(uintptr_t)dst, chip + src, len);
        break;
    case 7:
    case 8:
        if (!in_chip(dst, len)) {
            result = 2;
            break;
        }
        keep_before();
        for (i = 0; i < len; i++) {
            uint8_t v = ((const uint8_t *)(uintptr_t)src)[i];
            /* flash programs by clearing bits; an EEPROM just stores */
            chip[dst + i] = (data == 8 && chip_device == 2) ? (chip[dst + i] & v) : v;
        }
        if (!unwritten) {
            static int registered;
            if (!registered++)
                atexit(khr_backup_flush);
        }
        unwritten = 1;
        written_at = khr_frame_number() + 1;
        break;
    case 9:
        if (!in_chip(dst, len))
            result = 2;
        else if (memcmp(chip + dst, (const void *)(uintptr_t)src, len) != 0)
            result = 1; /* CARD_RESULT_FAILURE */
        break;
    default:
        fprintf(stderr, "khrevita: backup request %u not modelled: CARD_RESULT_UNSUPPORTED\n", data);
        result = 3;
        break;
    }
    cmd[0] = result;
    khr_pxi_reply(TAG_FS, data, 1);
}
