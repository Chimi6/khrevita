/* ov076's slot menu: two entries of its handler table (Data_ov076_020cd2d8), written in assembly in the decomp because
 * the originals set the flags after the load (ldr r0,[r0,#0x28]; cmp r0,#0; bx lr). Only r0 reaches the caller. */
#include "hal.h"

int SlotMenu_GetPanelState_020c8b50(const void *menu)
{
    return *(const int *)((const char *)menu + 0x28);
}

int SlotMenu_GetPanelStateAlt_020c8b58(const void *menu)
{
    return *(const int *)((const char *)menu + 0x28);
}
