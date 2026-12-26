/* The shared work area (0x027ff000-0x027fffff, mirrored at 0x02fff000) as the
 * boot ROM and the ARM7 leave it when the ARM9's entry runs. The cartridge
 * header is game data: it is read from the user's ROM at run time, never kept
 * in the repository. Offsets are within the 4 KiB page. */
#include "khr_runtime.h"

#include <stdio.h>
#include <string.h>

#include "khr_hw.h"

#define W16(off, v) (*(unsigned short *)(khr_hw_shared + (off)) = (unsigned short)(v))
#define W32(off, v) (*(unsigned int *)(khr_hw_shared + (off)) = (unsigned int)(v))

#define ROM_HEADER_SIZE 0x160

/* The owner's nickname or message (a DS always has a nickname): UTF-8 from the settings to the UTF-16 the firmware
 * keeps. The Avatar Menu shows them on the player's avatar. Headless runs have none unless the settings name one:
 * a new save's first avatar parts follow from it (GrantStartingRecords_02027670). */
static void owner_text(unsigned int at, unsigned int length_at, int max, const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    int n = 0;
    while (*p && n < max) {
        unsigned int c = *p++;
        if (c >= 0xc0 && c < 0xe0 && p[0])
            c = (c & 0x1f) << 6 | (*p++ & 0x3f);
        else if (c >= 0xe0 && c < 0xf0 && p[0] && p[1])
            c = (c & 0x0f) << 12 | (p[0] & 0x3fu) << 6 | (p[1] & 0x3fu), p += 2;
        else if (c >= 0x80)
            continue;
        W16(at + n * 2, c);
        n++;
    }
    W16(length_at, n);
}

/* Both as the settings have them now. Without a name it is "Sora", as a DS cannot be without one. */
static void owner_texts(void)
{
    const char *name = khr_setting("player_name", "");
    memset(khr_hw_shared + 0xc80 + 0x06, 0, 0x52 - 0x06); /* (a shorter one leaves nothing of the one before) */
    owner_text(0xc80 + 0x06, 0xc80 + 0x1a, KHR_OWNER_NAME, *name || khr_headless() ? name : "Sora");
    owner_text(0xc80 + 0x1c, 0xc80 + 0x50, KHR_OWNER_MESSAGE, khr_setting("player_message", ""));
}

extern unsigned char data_0206085c[]; /* the game's handoff between scenes; +0x68 bit 0: it has the owner's texts, censored, and asks no more */

/* The settings menu has changed one: the Avatar Menu takes them the next time it opens (InitProfilePanel_020613e0). */
void khr_owner_changed(void)
{
    owner_texts();
    data_0206085c[0x68] &= (unsigned char)~1u;
}

/* TickConnectState_02072a9c (patch): in Tag Mode, about twice a second, the game rolls one in 5000 for an avatar that
 * no DS sent: some 40 minutes a letter. The setting tag_letters=<seconds> asks for one that often on average (50 at
 * least; 0: the DS's odds). Nobody comes by with a DS here, so it is 5 minutes unless chosen otherwise (menu > Extras); in headless runs the DS's. */
int khr_tag_letters(void)
{
    return khr_setting_int("tag_letters", khr_headless() ? 0 : 300);
}

int khr_tag_letter_range(int range)
{
    int seconds = khr_tag_letters();
    return seconds <= 0 ? range : seconds < 51 ? 101 : seconds * 2 < range ? seconds * 2 : range;
}

int khr_shared_init(const char *rom_path)
{
    unsigned char header[ROM_HEADER_SIZE];
    unsigned int chip_id = 0x00007fc2u; /* maker 0xc2, 128 MiB */
    int ok = -1;

    memset(khr_hw_shared, 0, KHR_SHARED_SIZE);
    memset(header, 0, sizeof header);
    if (rom_path) {
        FILE *f = fopen(rom_path, "rb");
        if (f) {
            if (fread(header, 1, sizeof header, f) == sizeof header) {
                long size;
                ok = 0;
                if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0) {
                    unsigned int mib = (unsigned int)(((unsigned long)size + 0xfffff) >> 20);
                    unsigned int pow2 = 1;
                    while (pow2 < mib)
                        pow2 <<= 1;
                    chip_id = 0xc2u | ((pow2 - 1u) & 0xffu) << 8;
                }
            }
            fclose(f);
        }
        if (ok != 0)
            fprintf(stderr, "khrevita: cannot read the ROM header from %s\n", rom_path);
    }
    memcpy(khr_hw_shared + 0xe00, header, sizeof header); /* HW_ROM_HEADER_BUF */
    memcpy(khr_hw_shared + 0xa80, header, sizeof header); /* HW_CARD_ROM_HEADER */
    W32(0x800, chip_id);  /* card chip id (boot) */
    W32(0x804, chip_id);
    W32(0xc00, chip_id);  /* HW_BOOT_CHECK_INFO_BUF: chip id again */
    W32(0xc04, chip_id);
    W16(0xc40, 1);        /* boot type: ROM */
    W16(0xc30, 0xffff);   /* GBA slot module info (HW_CTRDG_MODULE_INFO_BUF): none */

    /* NVRAM user settings (HW_NVRAM_USER_INFO, 0x027ffc80): touch calibration
     * (two reference points, ADC and screen) and the language (English). */
    W16(0xc80 + 0x00, 5);       /* version */
    W16(0xc80 + 0x58, 0x02df);  /* adc x1 */
    W16(0xc80 + 0x5a, 0x032c);  /* adc y1 */
    khr_hw_shared[0xc80 + 0x5c] = 0x20;
    khr_hw_shared[0xc80 + 0x5d] = 0x20;
    W16(0xc80 + 0x5e, 0x0d3b);  /* adc x2 */
    W16(0xc80 + 0x60, 0x0ce7);  /* adc y2 */
    khr_hw_shared[0xc80 + 0x62] = 0xe0;
    khr_hw_shared[0xc80 + 0x63] = 0xa0;
    W16(0xc80 + 0x64, 1);       /* language: English */
    owner_texts();

    /* PXI: the FIFO tags the ARM7 has callbacks for (0x02ffff8c; the ARM9's own
     * are at 0x02ffff88). The runtime stands in for the ARM7: every tag. */
    W32(0xf8c, 0xfffffffeu);
    W16(0xcfa, 0x2082);   /* wireless channels allowed: 1, 7, 13 */
    W16(0xfa8, 0x2c00);   /* HW_BUTTON_XY_BUF: X, Y released, lid open */
    W32(0xfb0, 0xffffffffu); /* lock id flags: all free */
    W32(0xfb4, 0xffffffffu);
    return ok;
}
