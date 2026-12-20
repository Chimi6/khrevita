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

    /* PXI: the FIFO tags the ARM7 has callbacks for (0x02ffff8c; the ARM9's own
     * are at 0x02ffff88). The runtime stands in for the ARM7: every tag. */
    W32(0xf8c, 0xfffffffeu);
    W16(0xfa8, 0x2c00);   /* HW_BUTTON_XY_BUF: X, Y released, lid open */
    W32(0xfb0, 0xffffffffu); /* lock id flags: all free */
    W32(0xfb4, 0xffffffffu);
    return ok;
}
